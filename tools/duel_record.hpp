#pragma once

#include "persistence/game_save.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/theater_diplomacy.hpp"
#include <algorithm>
#include <chrono>
#include <charconv>
#include <limits>
#include <set>
#include <sstream>
#include <filesystem>
#include <fstream>
#include <numeric>

namespace ew4::tools {
inline rules::OpeningDoctrine parse_doctrine_name(std::string_view name) {
    if (name == "balanced") return rules::OpeningDoctrine::balanced;
    if (name == "continental_push") return rules::OpeningDoctrine::continental_push;
    if (name == "defensive_depth") return rules::OpeningDoctrine::defensive_depth;
    if (name == "maritime_flank") return rules::OpeningDoctrine::maritime_flank;
    if (name == "coalition_support") return rules::OpeningDoctrine::coalition_support;
    throw std::invalid_argument("Unknown opening doctrine name: " + std::string(name));
}

inline rules::DoctrineWeightProfile parse_doctrine_weights(std::string_view csv) {
    std::array<std::int32_t, 8> w{};
    std::size_t idx = 0;
    std::size_t pos = 0;
    while (pos <= csv.size() && idx < 8) {
        const auto comma = csv.find(',', pos);
        const auto tok = comma == csv.npos ? csv.substr(pos) : csv.substr(pos, comma - pos);
        int val = 0;
        const auto [end, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), val);
        if (ec != std::errc{} || end != tok.data() + tok.size() || val < 25 || val > 200) {
            throw std::invalid_argument("Doctrine weight must be an integer in [25, 200]");
        }
        w[idx++] = val;
        if (comma == csv.npos) break;
        pos = comma + 1;
    }
    if (idx != 8) throw std::invalid_argument("Expected exactly 8 comma-separated doctrine weights");
    return rules::DoctrineWeightProfile{w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]};
}

// The experiment operates on the executable's own parsed catalog in this process.
inline std::string apply_balance_trial(rules::CombatDefinitions& defs, std::string_view trial) {
    if (trial.empty() || trial == "standard") return {};
    std::ostringstream rows;
    bool has_rows = false;
    auto parse_int = [](std::string_view text, int lo, int hi) {
        int val = 0;
        const auto [end, err] = std::from_chars(text.data(), text.data() + text.size(), val);
        if (err != std::errc{} || end != text.data() + text.size() || val < lo || val > hi) {
            throw std::invalid_argument("Experiment integer parameter out of range");
        }
        return val;
    };
    auto set_seat = [&](int seat) {
        if (defs.ai_ablation.only_country >= 0 && defs.ai_ablation.only_country != seat) {
            throw std::invalid_argument("Conflicting seat-only ablation country ids in compound trial");
        }
        defs.ai_ablation.only_country = seat;
    };
    auto scale = [&](std::string_view field, int id, int level, int percent, int& value) {
        const auto adjusted = (static_cast<std::int64_t>(value) * percent + 50) / 100;
        if (adjusted > std::numeric_limits<int>::max()) throw std::overflow_error("Trial exceeds the catalog field");
        rows << field << '\t' << id << '\t' << level << '\t' << value << '\t' << adjusted << '\n';
        has_rows = true;
        value = static_cast<int>(adjusted);
    };

    std::size_t start = 0;
    while (start <= trial.size()) {
        const auto semi = trial.find(';', start);
        const auto clause = semi == trial.npos ? trial.substr(start) : trial.substr(start, semi - start);
        if (clause.empty() || clause == "standard") {
            if (semi == trial.npos) break;
            start = semi + 1;
            continue;
        }
        const auto split = clause.find('=');
        if (split == clause.npos) throw std::invalid_argument("Expected parameter=value");
        const auto key = clause.substr(0, split);
        const auto rhs = clause.substr(split + 1);

        if (key == "seat-style-weights") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected seat-style-weights=<seat>:<w0..w7>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const auto w = parse_doctrine_weights(rhs.substr(colon + 1));
            auto& ov = defs.ai_ablation.seat_style_overrides[seat];
            ov.weights = w;
            ov.lock_profile = true;
            rows << "ai_ablation.seat_style_weights\t" << seat << "\t0\t100\t" << w.offense_tempo << '\n';
            has_rows = true;
        } else if (key == "seat-doctrine") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected seat-doctrine=<seat>:<name>");
            const int seat = parse_int(rhs.substr(0, colon), 0, 255);
            const auto doc = parse_doctrine_name(rhs.substr(colon + 1));
            const bool existed = defs.ai_ablation.seat_style_overrides.contains(seat);
            auto& ov = defs.ai_ablation.seat_style_overrides[seat];
            ov.forced_doctrine = doc;
            if (!existed) ov.weights = rules::default_doctrine_profile(doc);
            ov.lock_profile = true;
            rows << "ai_ablation.seat_doctrine\t" << seat << "\t0\t0\t" << static_cast<int>(doc) << '\n';
            has_rows = true;
        } else if (key == "doctrine-preset") {
            const auto colon = rhs.find(':');
            if (colon == rhs.npos) throw std::invalid_argument("Expected doctrine-preset=<name>:<w0..w7>");
            const auto doc = parse_doctrine_name(rhs.substr(0, colon));
            const auto w = parse_doctrine_weights(rhs.substr(colon + 1));
            defs.ai_ablation.doctrine_preset_overrides[doc] = w;
            rows << "ai_ablation.doctrine_preset\t" << static_cast<int>(doc) << "\t0\t100\t" << w.offense_tempo << '\n';
            has_rows = true;
        } else {
            const int percent = parse_int(rhs, 0, 1000);
            if (key == "recruit-gold") {
                for (auto& [id, card] : defs.cards)
                    if (card.kind == rules::CardKind::recruit) scale("cards.money", id, card.grade, percent, card.money);
            } else if (key == "cavalry-gold" || key == "artillery-gold" || key == "navy-gold") {
                const auto target_cat = key == "cavalry-gold"   ? rules::ArmyCategory::cavalry
                                      : key == "artillery-gold" ? rules::ArmyCategory::artillery
                                                                : rules::ArmyCategory::navy;
                for (auto& [id, card] : defs.cards) {
                    if (card.kind != rules::CardKind::recruit) continue;
                    bool match = false;
                    for (const auto& a : defs.armies) {
                        if (a.type == card.army_type && a.category == target_cat) { match = true; break; }
                    }
                    if (match) {
                        scale("cards.money", id, card.grade, percent, card.money);
                        scale("cards.industry", id, card.grade, percent, card.industry);
                    }
                }
            } else if (key == "upkeep-food") {
                for (std::size_t i = 0; i < defs.armies.size(); ++i) {
                    if (defs.armies[i].consumption > 0)
                        scale("armies.consumption", static_cast<int>(i), 0, percent, defs.armies[i].consumption);
                }
            } else if (key == "city-industry") {
                for (int b : {0, 1, 2, 3}) {
                    if (!defs.construction_income.contains(b)) continue;
                    auto& levels = defs.construction_income.at(b);
                    for (std::size_t i = 0; i < levels.size(); ++i)
                        scale("construction_income.industry", b, static_cast<int>(i + 1), percent, levels[i].industry);
                }
            } else if (key == "city-tax" || key == "farm-food") {
                const bool tax = key == "city-tax";
                const int building = tax ? 0 : 4;
                auto& levels = defs.construction_income.at(building);
                for (std::size_t i = 0; i < levels.size(); ++i)
                    scale(tax ? "construction_income.money" : "construction_income.food", building,
                          static_cast<int>(i + 1), percent, tax ? levels[i].money : levels[i].food);
                if (tax)
                    for (auto& [id, value] : defs.capital_tax) scale("capital_tax", id, 0, percent, value);
            } else if (key == "ablate-breach-seq") {
                defs.ai_ablation.disable_breach_sequencing = (percent > 0);
                rows << "ai_ablation.disable_breach_sequencing\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-combined-arms") {
                defs.ai_ablation.disable_breach_sequencing = (percent > 0);
                defs.ai_ablation.disable_combined_screen = (percent > 0);
                rows << "ai_ablation.disable_combined_arms\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-joint-tree") {
                defs.ai_ablation.disable_joint_tree = (percent > 0);
                rows << "ai_ablation.disable_joint_tree\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-stall-rot") {
                defs.ai_ablation.disable_stall_rotation = (percent > 0);
                rows << "ai_ablation.disable_stall_rotation\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "legacy-joint-eval") {
                defs.ai_ablation.legacy_joint_eval = (percent > 0);
                rows << "ai_ablation.legacy_joint_eval\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-dbn") {
                defs.ai_ablation.disable_dbn_belief = (percent > 0);
                rows << "ai_ablation.disable_dbn_belief\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-ismcts") {
                defs.ai_ablation.disable_ismcts_ensemble = (percent > 0);
                rows << "ai_ablation.disable_ismcts_ensemble\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-active-recon") {
                defs.ai_ablation.disable_active_recon = (percent > 0);
                rows << "ai_ablation.disable_active_recon\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-calibrated-combat") {
                defs.ai_ablation.use_lanchester_uncalibrated = (percent > 0);
                rows << "ai_ablation.use_lanchester_uncalibrated\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-scsa-subfronts") {
                defs.ai_ablation.disable_scsa_subfronts = (percent > 0);
                rows << "ai_ablation.disable_scsa_subfronts\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-oep-tactics") {
                defs.ai_ablation.disable_oep_tactics = (percent > 0);
                rows << "ai_ablation.disable_oep_tactics\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-flex-horizon") {
                defs.ai_ablation.disable_flexible_horizon = (percent > 0);
                rows << "ai_ablation.disable_flexible_horizon\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ablate-asym-abstraction") {
                defs.ai_ablation.disable_asymmetric_abstraction = (percent > 0);
                rows << "ai_ablation.disable_asymmetric_abstraction\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "ply1-only") {
                defs.ai_ablation.joint_ply1_only = (percent > 0);
                rows << "ai_ablation.joint_ply1_only\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
                has_rows = true;
            } else if (key == "seat-ablate-breach-seq") {
                set_seat(percent);
                defs.ai_ablation.disable_breach_sequencing = true;
                rows << "ai_ablation.seat_breach_seq\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-combined-arms") {
                set_seat(percent);
                defs.ai_ablation.disable_breach_sequencing = true;
                defs.ai_ablation.disable_combined_screen = true;
                rows << "ai_ablation.seat_combined_arms\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-joint-tree") {
                set_seat(percent);
                defs.ai_ablation.disable_joint_tree = true;
                rows << "ai_ablation.seat_joint_tree\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-stall-rot") {
                set_seat(percent);
                defs.ai_ablation.disable_stall_rotation = true;
                rows << "ai_ablation.seat_stall_rot\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-legacy-joint-eval") {
                set_seat(percent);
                defs.ai_ablation.legacy_joint_eval = true;
                rows << "ai_ablation.seat_legacy_joint_eval\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-dbn") {
                set_seat(percent);
                defs.ai_ablation.disable_dbn_belief = true;
                rows << "ai_ablation.seat_dbn\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-ismcts") {
                set_seat(percent);
                defs.ai_ablation.disable_ismcts_ensemble = true;
                rows << "ai_ablation.seat_ismcts\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-active-recon") {
                set_seat(percent);
                defs.ai_ablation.disable_active_recon = true;
                rows << "ai_ablation.seat_active_recon\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-calibrated-combat") {
                set_seat(percent);
                defs.ai_ablation.use_lanchester_uncalibrated = true;
                rows << "ai_ablation.seat_calibrated_combat\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-scsa-subfronts") {
                set_seat(percent);
                defs.ai_ablation.disable_scsa_subfronts = true;
                rows << "ai_ablation.seat_scsa_subfronts\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-oep-tactics") {
                set_seat(percent);
                defs.ai_ablation.disable_oep_tactics = true;
                rows << "ai_ablation.seat_oep_tactics\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-flex-horizon") {
                set_seat(percent);
                defs.ai_ablation.disable_flexible_horizon = true;
                rows << "ai_ablation.seat_flex_horizon\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ablate-asym-abstraction") {
                set_seat(percent);
                defs.ai_ablation.disable_asymmetric_abstraction = true;
                rows << "ai_ablation.seat_asym_abstraction\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else if (key == "seat-ply1-only") {
                set_seat(percent);
                defs.ai_ablation.joint_ply1_only = true;
                rows << "ai_ablation.seat_ply1_only\t" << percent << "\t0\t0\t1\n";
                has_rows = true;
            } else {
                throw std::invalid_argument("Unknown experiment parameter");
            }
        }
        if (semi == trial.npos) break;
        start = semi + 1;
    }
    if (!has_rows) return {};
    return "catalog_field\tid\tlevel\toriginal\tcandidate\n" + rows.str();
}

inline void write_checkpoint(const std::filesystem::path& path, const runtime::GameState& game,
                             const rules::CombatDefinitions& defs,
                             const std::optional<persistence::BattleViewport>& viewport={},
                             std::uint64_t generation=1) {
    const auto data = persistence::encode_game_save(game,generation,defs,viewport);
    std::ofstream file;
    file.exceptions(std::ios::badbit | std::ios::failbit);
    file.open(path,std::ios::binary);
    file.write(reinterpret_cast<const char*>(data.data()),static_cast<std::streamsize>(data.size()));
    file.close();
}

// Measurements observe committed game state; their clocks and files never feed the AI.
class DuelRecord {
public:
    using Clock = std::chrono::steady_clock;
    DuelRecord(const std::filesystem::path& directory, const std::string& scenario, int seat,
               unsigned seed, const std::string& home, const std::string& away, bool domination,
               bool steady, int limit, const std::string& content,
               const std::string& tuning, const std::string& changes) : directory_(directory), seat_(seat) {
        if (!std::filesystem::create_directory(directory))
            throw std::runtime_error("Experiment output must be a new directory");
        open(rows_, "rounds.tsv");
        open(commands_, "commands.tsv");
        open(cities_,"cities.tsv");
        open(isolated_,"isolated-forces.tsv");
        isolated_ << "round\tseat\tcountry\tunit_id\ttile\tarmy_type\tstrength\n";
        cities_ << "round\ttile\tprevious_seat\tnew_seat\theld_since\tstep\n";
        open(timing_, "timing.tsv");
        open(country_time_, "country-turns.tsv");
        country_time_ << "round\tcountry\tfirst_step\tnext_step\telapsed_us\n";
        open(theater_, "theater-metrics.tsv");
        theater_ << "round\tseat\tcountry\tdoctrine\tdirective_count\tassigned_reserves\tsupport_sector"
                 << "\tsupport_money\tsupport_industry\tisolated_units\tdisrupted_cities\thonors_count"
                 << "\tdiplomatic_events\thegemony_controlled\thegemony_total\thegemony_hold\n";
        std::ofstream meta;
        open(meta, "experiment.tsv");
        meta << "scenario\tseat\tseed\tplayer_policy\tenemy_policy\tdomination\tsteady\tobservation_rounds\tcontent\ttuning\n"
             << scenario << '\t' << seat << '\t' << seed << '\t' << home << '\t' << away << '\t'
             << domination << '\t' << steady << '\t' << limit << '\t' << content << '\t' << tuning << '\n';
        if (!changes.empty()) {
            std::ofstream parameters;
            open(parameters,"catalog-changes.tsv");
            parameters << changes;
        }
        rows_ << "round\tseat\tcountry\tgold\tindustry\tfood\ttiles\tcities\tports\tunits\tships"
                 "\tstrength\tkills\tflags\tcity_gains\tcity_losses\tmission\tsector\ttarget\tissued\tdepot_stock\tmanufacturing\tin_transit\tequipped\tunits_created\tunits_removed\tdefeated\treserve_city\treserve_unit\treserve_tile\texpedition_transport\ttransport_tile\texpedition_ship\tship_tile\n";
        commands_ << "step\tround\tseat\tkind\tsource\ttarget\tcard\toffer\n";
        timing_ << "round\tplanning_ticks\tplanning_p95_us\tsettlements\tsettle_p95_us\telapsed_ms\n";
    }
    void command(int step, int round, int seat, const std::string& kind, int source, int target, int card, int offer) {
        commands_ << step << '\t' << round << '\t' << seat << '\t' << kind << '\t' << source << '\t'
                  << target << '\t' << card << '\t' << offer << '\n';
    }
    void country_boundary(int round, int country, int step) {
        if (round==timed_round_ && country==timed_country_) return;
        const auto now=Clock::now();
        if (timed_country_>=0) {
            country_time_ << timed_round_ << '\t' << timed_country_ << '\t' << first_step_ << '\t'
                          << step << '\t' << std::chrono::duration_cast<std::chrono::microseconds>(now-country_start_).count()
                          << '\n';
        }
        timed_round_=round;
        timed_country_=country;
        first_step_=step;
        country_start_=now;
    }
    void observe_recruitment(int country, std::uint64_t before, std::uint64_t after) {
        if (before != after) ++created_[country]; // One committed card creates one unit, including a fortress.
    }
    void timed(bool planning, Clock::time_point start) {
        (planning ? planning_ : settlements_).push_back(
            std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-start).count());
    }
    void observe_cities(const runtime::GameState& game, int step) {
        for (int tile : city_tiles_) {
            const auto& site = game.position.tiles[tile];
            const int owner = site.construction && site.construction->type == 0 ? site.country.value_or(-1) : -1;
            if (owner == city_owner_[tile]) continue;
            cities_ << game.battle.round << '\t' << tile << '\t' << city_owner_[tile] << '\t'
                    << owner << '\t' << held_since_[tile] << '\t' << step << '\n';
            ++gains_[owner];
            ++losses_[city_owner_[tile]];
            held_since_[tile] = game.battle.round;
            city_owner_[tile] = owner;
        }
    }
    void snapshot(const runtime::GameState& game, const rules::CombatDefinitions& defs,
                  const rules::FrontOrder* advisor_order = nullptr) {
        const auto& p = game.position;
        if (city_owner_.empty()) {
            city_owner_.assign(p.tiles.size(),-1);
            held_since_.assign(p.tiles.size(),game.battle.round);
            for (int tile = 0; tile < p.grid.tile_count(); ++tile) {
                const auto& t = p.tiles[tile];
                if (!t.construction || t.construction->type != 0) continue;
                city_tiles_.push_back(tile);
                city_owner_[tile] = t.country.value_or(-1);
            }
        } else observe_cities(game,0);
        const auto hegemony = game.battle.entry_mode == rules::ConquestEntryMode::hegemony_objectives
            ? rules::evaluate_hegemony_progress(p, game.battle)
            : rules::HegemonyProgress{};
        // Owner-attributed force accounting strictly by `cell.force_country()` across the board
        // (eliminating allied-guest attribution corruption and capturing expeditionary forces abroad).
        struct OwnerForceStats {
            int units = 0;
            int ships = 0;
            int strength = 0;
            int equipped = 0;
            int isolated = 0;
            int unit_flags = 0;
            std::vector<int> tiles{};
            std::set<std::uint64_t> unit_ids{};
            int unidentifiable = 0;
        };
        std::map<int, OwnerForceStats> force_by_owner;
        for (int tile = 0; tile < static_cast<int>(p.tiles.size()); ++tile) {
            const auto& t = p.tiles[static_cast<std::size_t>(tile)];
            if (!t.unit) continue;
            const auto owner = t.force_country();
            if (!owner) continue;
            auto& fs = force_by_owner[*owner];
            ++fs.units;
            fs.strength += t.unit->strength;
            if (defs.armies.at(t.unit->definition_index).category == rules::ArmyCategory::navy) ++fs.ships;
            if (t.unit->equipment != rules::OrdnanceId::none) ++fs.equipped;
            if (t.unit->turns_isolated > 0) ++fs.isolated;
            fs.unit_flags += rules::battle_objective_markers(t).unit;
            fs.tiles.push_back(tile);
            if (t.unit->identity != 0) fs.unit_ids.insert(t.unit->identity);
            else ++fs.unidentifiable;
        }
        for (const auto& [id, country] : p.countries) {
            const auto& order = id == seat_ && advisor_order ? *advisor_order : country.front;
            int reserve_tile = -1, transport_tile = -1, ship_tile = -1;
            int cities = 0, ports = 0, flags = 0, stock = 0, work = 0;
            int disrupted_cities = 0;
            bool has_recruitment_site = false;
            for (int i : country.territory_order) {
                const auto& t = p.tiles.at(static_cast<std::size_t>(i));
                if (t.industry_disrupted) ++disrupted_cities;
                if (t.construction && t.construction->type >= 0 && t.construction->type <= 3)
                    has_recruitment_site = true;
                flags += rules::battle_objective_markers(t).area;
                cities += t.construction && t.construction->type == 0;
                ports += t.construction && t.construction->type == 3;
                if (auto depot = p.depots.find(i); depot != p.depots.end()) {
                    stock += std::accumulate(depot->second.stock.begin(), depot->second.stock.end(), 0);
                    work += depot->second.production != rules::OrdnanceId::none;
                }
            }
            const auto fs_it = force_by_owner.find(id);
            const OwnerForceStats empty_fs{};
            const auto& fs = fs_it != force_by_owner.end() ? fs_it->second : empty_fs;
            const int units = fs.units;
            const int ships = fs.ships;
            const int strength = fs.strength;
            const int equipped = fs.equipped;
            const int isolated_units = fs.isolated;
            flags += fs.unit_flags;
            for (int tile : fs.tiles) {
                const auto& u = *p.tiles[static_cast<std::size_t>(tile)].unit;
                if (u.identity) {
                    if (u.identity == order.reserve_unit) reserve_tile = tile;
                    if (u.identity == order.expedition_transport) transport_tile = tile;
                    if (u.identity == order.expedition_ship) ship_tile = tile;
                }
            }
            if (!has_recruitment_site && units > 0) {
                for (int tile : fs.tiles) {
                    const auto& unit = p.tiles[static_cast<std::size_t>(tile)].unit;
                    if (unit) isolated_ << game.battle.round << '\t' << id << '\t' << country.name << '\t'
                                       << unit->identity << '\t' << tile << '\t'
                                       << defs.armies.at(unit->definition_index).type << '\t' << unit->strength << '\n';
                }
            }
            const int created = created_[id];
            int removed = 0;
            if (fs.unidentifiable == 0 && prev_unit_ids_.contains(id)) {
                for (const auto old_uid : prev_unit_ids_.at(id)) {
                    if (!fs.unit_ids.contains(old_uid)) ++removed;
                }
            } else if (fs.unidentifiable > 0) {
                const auto previous = unit_count_.find(id);
                removed = previous == unit_count_.end() ? 0 : std::max(0, previous->second + created - units);
            }
            prev_unit_ids_[id] = fs.unit_ids;
            unit_count_[id] = units;
            const auto& funds = country.resources;
            rows_ << game.battle.round << '\t' << id << '\t' << country.name << '\t' << funds.money << '\t'
                  << funds.industry << '\t' << funds.food << '\t' << country.territory_order.size() << '\t'
                  << cities << '\t' << ports << '\t' << units << '\t' << ships << '\t' << strength << '\t'
                  << std::accumulate(country.kills_by_type.begin(),country.kills_by_type.end(),0) << '\t'
                  << flags << '\t' << gains_[id] << '\t' << losses_[id] << '\t' << static_cast<int>(order.mission) << '\t' << order.sector << '\t'
                  << order.target << '\t' << order.issued_round << '\t' << stock << '\t' << work << '\t'
                  << std::count_if(p.consignments.begin(),p.consignments.end(),[&](const auto& c){return c.country==id;})
                  << '\t' << equipped << '\t' << created << '\t' << removed
                  << '\t' << rules::country_is_defeated(p,id) << '\t' << order.reserve_city << '\t'
                  << order.reserve_unit << '\t' << reserve_tile << '\t' << order.expedition_transport
                  << '\t' << transport_tile << '\t' << order.expedition_ship << '\t' << ship_tile << '\n';
            int assigned_reserves = 0;
            for (const auto& [sec_id, dir] : country.theater_directives) {
                (void)sec_id;
                assigned_reserves += static_cast<int>(dir.assigned_reserves.size());
            }
            const int honors_count = static_cast<int>(std::count_if(
                p.national_honors.begin(), p.national_honors.end(),
                [&](const auto& h) { return h.country == id; }));
            const int dip_events = static_cast<int>(std::count_if(
                p.diplomatic_events.begin(), p.diplomatic_events.end(),
                [&](const auto& e) { return e.actor_a == id || e.actor_b == id; }));
            const int heg_ctrl = id == seat_ ? hegemony.controlled : 0;
            const int heg_tot = id == seat_ ? hegemony.total : 0;
            const int heg_hold = id == seat_ ? hegemony.hold_current : 0;
            theater_ << game.battle.round << '\t' << id << '\t' << country.name << '\t'
                     << rules::opening_doctrine_name(country.opening_doctrine) << '\t'
                     << static_cast<int>(country.theater_directives.size()) << '\t' << assigned_reserves << '\t'
                     << country.support_sector << '\t' << country.support_grant.money << '\t'
                     << country.support_grant.industry << '\t' << isolated_units << '\t' << disrupted_cities << '\t'
                     << honors_count << '\t' << dip_events << '\t' << heg_ctrl << '\t' << heg_tot << '\t'
                     << heg_hold << '\n';
        }
        created_.clear();
        gains_.clear();
        losses_.clear();
        cities_.flush();
        rows_.flush();
        isolated_.flush();
        theater_.flush();
    }
    void finish_round(int round) {
        timing_ << round << '\t' << planning_.size() << '\t' << percentile(planning_) << '\t'
                << settlements_.size() << '\t' << percentile(settlements_) << '\t'
                << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-round_start_).count() << '\n';
        planning_.clear();
        settlements_.clear();
        round_start_ = Clock::now();
    }
    void checkpoint(const runtime::GameState& game, const rules::CombatDefinitions& defs, const char* filename) {
        write_checkpoint(directory_/filename,game,defs);
    }
    void complete(int steps) {
        std::ofstream file;
        open(file,"steps.txt");
        file << steps << '\n';
    }
    void failure(const std::string& reason) {
        std::ofstream file;
        open(file,"failure.txt");
        file << reason << '\n';
    }
private:
    void open(std::ofstream& stream, const char* filename) {
        stream.exceptions(std::ios::failbit | std::ios::badbit);
        stream.open(directory_/filename);
    }
    static long long percentile(std::vector<long long>& samples) {
        if (samples.empty()) return 0;
        auto it = samples.begin() + (samples.size()*95+99)/100-1;
        std::nth_element(samples.begin(),it,samples.end());
        return *it;
    }
    std::filesystem::path directory_;
    std::ofstream rows_, commands_, timing_, cities_, country_time_, isolated_, theater_;
    int timed_round_=-1, timed_country_=-1, first_step_=0;
    Clock::time_point country_start_;
    int seat_;
    std::vector<int> city_tiles_, city_owner_, held_since_;
    std::map<int,int> gains_, losses_, created_, unit_count_;
    std::map<int,std::set<std::uint64_t>> prev_unit_ids_;
    std::vector<long long> planning_, settlements_;
    Clock::time_point round_start_ = Clock::now();
};
} // namespace ew4::tools
