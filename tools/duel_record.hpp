#pragma once

#include "persistence/game_save.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/theater_diplomacy.hpp"
#include <algorithm>
#include <chrono>
#include <charconv>
#include <limits>
#include <sstream>
#include <filesystem>
#include <fstream>
#include <numeric>

namespace ew4::tools {
// The experiment operates on the executable's own parsed catalog in this process.
inline std::string apply_balance_trial(rules::CombatDefinitions& defs, std::string_view trial) {
    if (trial == "standard") return {};
    const auto split = trial.find('=');
    if (split == trial.npos) throw std::invalid_argument("Expected parameter=percent");
    const auto key = trial.substr(0,split);
    const auto number = trial.substr(split+1);
    int percent = 0;
    const auto [end,error] = std::from_chars(number.data(),number.data()+number.size(),percent);
    if (error != std::errc{} || end != number.data()+number.size() || percent < 0 || percent > 1000)
        throw std::invalid_argument("Experiment percentage must be an integer between 0 and 1000");
    std::ostringstream receipt;
    receipt << "catalog_field\tid\tlevel\toriginal\tcandidate\n";
    auto scale = [&](std::string_view field, int id, int level, int& value) {
        const auto adjusted = (static_cast<std::int64_t>(value)*percent + 50)/100;
        if (adjusted > std::numeric_limits<int>::max()) throw std::overflow_error("Trial exceeds the catalog field");
        receipt << field << '\t' << id << '\t' << level << '\t' << value << '\t' << adjusted << '\n';
        value = static_cast<int>(adjusted);
    };
    if (key == "recruit-gold") {
        for (auto& [id,card] : defs.cards)
            if (card.kind == rules::CardKind::recruit) scale("cards.money",id,card.grade,card.money);
    } else if (key == "cavalry-gold" || key == "artillery-gold" || key == "navy-gold") {
        const auto target_cat = key == "cavalry-gold" ? rules::ArmyCategory::cavalry
                              : key == "artillery-gold" ? rules::ArmyCategory::artillery
                                                        : rules::ArmyCategory::navy;
        for (auto& [id, card] : defs.cards) {
            if (card.kind != rules::CardKind::recruit) continue;
            bool match = false;
            for (const auto& a : defs.armies) {
                if (a.type == card.army_type && a.category == target_cat) { match = true; break; }
            }
            if (match) {
                scale("cards.money", id, card.grade, card.money);
                scale("cards.industry", id, card.grade, card.industry);
            }
        }
    } else if (key == "upkeep-food") {
        for (std::size_t i = 0; i < defs.armies.size(); ++i) {
            if (defs.armies[i].consumption > 0) scale("armies.consumption", static_cast<int>(i), 0, defs.armies[i].consumption);
        }
    } else if (key == "city-industry") {
        for (int b : {0, 1, 2, 3}) {
            if (!defs.construction_income.contains(b)) continue;
            auto& levels = defs.construction_income.at(b);
            for (std::size_t i = 0; i < levels.size(); ++i)
                scale("construction_income.industry", b, static_cast<int>(i + 1), levels[i].industry);
        }
    } else if (key == "city-tax" || key == "farm-food") {
        const bool tax = key == "city-tax";
        const int building = tax ? 0 : 4;
        auto& levels = defs.construction_income.at(building);
        for (std::size_t i=0; i<levels.size(); ++i)
            scale(tax ? "construction_income.money" : "construction_income.food",building,
                  static_cast<int>(i+1), tax ? levels[i].money : levels[i].food);
        if (tax)
            for (auto& [id,value] : defs.capital_tax) scale("capital_tax",id,0,value);
    } else if (key == "ablate-breach-seq") {
        defs.ai_ablation.disable_breach_sequencing = (percent > 0);
        receipt << "ai_ablation.disable_breach_sequencing\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
    } else if (key == "ablate-combined-arms") {
        defs.ai_ablation.disable_breach_sequencing = (percent > 0);
        defs.ai_ablation.disable_combined_screen = (percent > 0);
        receipt << "ai_ablation.disable_combined_arms\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
    } else if (key == "ablate-joint-tree") {
        defs.ai_ablation.disable_joint_tree = (percent > 0);
        receipt << "ai_ablation.disable_joint_tree\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
    } else if (key == "ablate-stall-rot") {
        defs.ai_ablation.disable_stall_rotation = (percent > 0);
        receipt << "ai_ablation.disable_stall_rotation\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
    } else if (key == "legacy-joint-eval") {
        defs.ai_ablation.legacy_joint_eval = (percent > 0);
        receipt << "ai_ablation.legacy_joint_eval\t0\t0\t0\t" << (percent > 0 ? 1 : 0) << '\n';
    } else if (key == "seat-ablate-breach-seq") {
        defs.ai_ablation.only_country = percent;
        defs.ai_ablation.disable_breach_sequencing = true;
        receipt << "ai_ablation.seat_breach_seq\t" << percent << "\t0\t0\t1\n";
    } else if (key == "seat-ablate-combined-arms") {
        defs.ai_ablation.only_country = percent;
        defs.ai_ablation.disable_breach_sequencing = true;
        defs.ai_ablation.disable_combined_screen = true;
        receipt << "ai_ablation.seat_combined_arms\t" << percent << "\t0\t0\t1\n";
    } else if (key == "seat-ablate-joint-tree") {
        defs.ai_ablation.only_country = percent;
        defs.ai_ablation.disable_joint_tree = true;
        receipt << "ai_ablation.seat_joint_tree\t" << percent << "\t0\t0\t1\n";
    } else if (key == "seat-ablate-stall-rot") {
        defs.ai_ablation.only_country = percent;
        defs.ai_ablation.disable_stall_rotation = true;
        receipt << "ai_ablation.seat_stall_rot\t" << percent << "\t0\t0\t1\n";
    } else if (key == "seat-legacy-joint-eval") {
        defs.ai_ablation.only_country = percent;
        defs.ai_ablation.legacy_joint_eval = true;
        receipt << "ai_ablation.seat_legacy_joint_eval\t" << percent << "\t0\t0\t1\n";
    } else throw std::invalid_argument("Unknown experiment parameter");
    return receipt.str();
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
        for (const auto& [id, country] : p.countries) {
            const auto& order = id == seat_ && advisor_order ? *advisor_order : country.front;
            int reserve_tile=-1, transport_tile=-1, ship_tile=-1;
            int cities=0, ports=0, units=0, ships=0, strength=0, flags=0, stock=0, work=0, equipped=0;
            int isolated_units=0, disrupted_cities=0;
            bool has_recruitment_site = false;
            for (int i : country.territory_order) {
                const auto& t = p.tiles.at(i);
                if (t.industry_disrupted) ++disrupted_cities;
                if (t.construction && t.construction->type >= 0 && t.construction->type <= 3)
                    has_recruitment_site = true;
                const auto markers = rules::battle_objective_markers(t);
                flags += markers.area + markers.unit;
                cities += t.construction && t.construction->type == 0;
                ports += t.construction && t.construction->type == 3;
                if (auto depot=p.depots.find(i); depot!=p.depots.end()) {
                    stock+=std::accumulate(depot->second.stock.begin(),depot->second.stock.end(),0);
                    work+=depot->second.production!=rules::OrdnanceId::none;
                }
                if (!t.unit) continue;
                if (t.unit->turns_isolated > 0) ++isolated_units;
                if (t.unit->identity) {
                    if (t.unit->identity==order.reserve_unit) reserve_tile=i;
                    if (t.unit->identity==order.expedition_transport) transport_tile=i;
                    if (t.unit->identity==order.expedition_ship) ship_tile=i;
                }
                equipped+=t.unit->equipment!=rules::OrdnanceId::none;
                ++units;
                strength += t.unit->strength;
                ships += defs.armies.at(t.unit->definition_index).category == rules::ArmyCategory::navy;
            }
            if (!has_recruitment_site && units > 0) {
                for (int tile : country.territory_order) {
                    const auto& unit = p.tiles[tile].unit;
                    if (unit) isolated_ << game.battle.round << '\t' << id << '\t' << country.name << '\t'
                                       << unit->identity << '\t' << tile << '\t'
                                       << defs.armies.at(unit->definition_index).type << '\t' << unit->strength << '\n';
                }
            }
            const auto previous = unit_count_.find(id);
            const int created = created_[id];
            const int removed = previous == unit_count_.end() ? 0 : previous->second + created - units;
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
    std::vector<long long> planning_, settlements_;
    Clock::time_point round_start_ = Clock::now();
};
} // namespace ew4::tools
