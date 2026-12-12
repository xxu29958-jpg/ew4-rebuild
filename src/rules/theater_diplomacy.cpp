#include "rules/theater_diplomacy.hpp"

#include "rules/ai_allegiance.hpp"
#include "rules/ai_execution.hpp"
#include "rules/attack_targets.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/theater_joint_tree.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <set>
#include <span>
#include <tuple>
#include <vector>

namespace ew4::rules {
namespace {

int focus_sector_for(const CombatSnapshot& board, int country) {
    if (!board.countries.contains(country)) return -1;
    const auto& nation = board.countries.at(country);
    if (nation.support_sector >= 0) return nation.support_sector;
    if (!nation.theater_directives.empty()) {
        const TheaterDirective* best = nullptr;
        for (const auto& [sec, dir] : nation.theater_directives) {
            (void)sec;
            if (!best || dir.priority > best->priority) best = &dir;
        }
        if (best) return best->sector;
    }
    if (nation.front.sector >= 0) return nation.front.sector;
    for (int tile : formation_tiles(board, country)) {
        const auto& cell = board.tiles[tile];
        if (cell.unit) return cell.unit->command_sector >= 0 ? cell.unit->command_sector : site_sector(board, tile);
    }
    for (int tile : nation.territory_order) {
        if (board.tiles[tile].construction) return site_sector(board, tile);
    }
    return board.player_sector >= 0 ? board.player_sector : 0;
}

ResourceAmounts national_reserve(const CombatSnapshot& board, int country) {
    const auto& nation = board.countries.at(country);
    ResourceAmounts reserve = nation.resources;
    for (const auto& [sec, budget] : nation.sector_budgets) {
        (void)sec;
        reserve.money -= budget.money;
        reserve.industry -= budget.industry;
    }
    reserve.money = std::max(0, reserve.money);
    reserve.industry = std::max(0, reserve.industry);
    return reserve;
}

bool matches_code(const CombatCountrySnapshot& nation, std::string_view code) {
    return nation.name == code || nation.army_country_name == code;
}

bool directive_targets_country_fog_safe(const CombatSnapshot& board, const CombatCountrySnapshot& nation,
                                        std::span<const std::uint8_t> visible, int target_tile, int partner) {
    if (target_tile < 0 || target_tile >= board.grid.tile_count()) return false;
    const auto& cell = board.tiles[static_cast<std::size_t>(target_tile)];
    const bool seen = !board.city_industry ||
                      (static_cast<std::size_t>(target_tile) < visible.size() &&
                       visible[static_cast<std::size_t>(target_tile)] > 0);
    if (seen) {
        return cell.country == partner || cell.force_country() == partner;
    }
    // Unseen tile: only public land/settlement sovereignty or actor's own remembered contacts may be consulted.
    // NEVER read raw open-sea `cell.country` or unseen `cell.unit` / `cell.guest_country`!
    if ((cell.terrain_id != 1 || cell.construction) && cell.country == partner) {
        return true;
    }
    for (const auto& [uid, contact] : nation.observed_contacts) {
        (void)uid;
        if (contact.owner == partner && contact.last_tile == target_tile) {
            return true;
        }
    }
    return false;
}

void purge_invalidated_war_plans(CombatSnapshot& board, const CombatDefinitions& defs, AiExecutionState* ai, int a,
                                 int b) {
    auto clean_one = [&](int actor, int partner) {
        if (!board.countries.contains(actor)) return;
        const auto visible = compute_theater_visibility(board, defs, actor);
        auto& nation = board.countries.at(actor);
        for (auto it = nation.theater_directives.begin(); it != nation.theater_directives.end();) {
            if (it->second.mission != FrontMission::defend &&
                directive_targets_country_fog_safe(board, nation, visible, it->second.target, partner)) {
                it = nation.theater_directives.erase(it);
            } else {
                ++it;
            }
        }
        if (nation.front.mission != FrontMission::defend &&
            directive_targets_country_fog_safe(board, nation, visible, nation.front.target, partner)) {
            nation.front.target = -1;
            nation.front.mission = FrontMission::defend;
            nation.front.sector = -1;
            nation.front.approach = -1;
            nation.front.stalled = 0;
            nation.front.reserve_city = -1;
            nation.front.reserve_unit = 0;
            nation.front.expedition_ship = 0;
            nation.front.expedition_transport = 0;
        }
        if (nation.front.target < 0 || nation.front.mission != FrontMission::advance) {
            nation.front.expedition_ship = 0;
            nation.front.expedition_transport = 0;
        }
        if (nation.front.target < 0) {
            nation.front.sector = -1;
            nation.front.reserve_city = -1;
            nation.front.reserve_unit = 0;
        }
        if (ai) {
            if (ai->submitted && ai->submitted->country == actor &&
                (ai->submitted->kind == AiCommandKind::attack || ai->submitted->kind == AiCommandKind::steady_attack ||
                 ai->submitted->kind == AiCommandKind::move) &&
                directive_targets_country_fog_safe(board, nation, visible, ai->submitted->target, partner)) {
                ai->submitted.reset();
            }
            if (ai->followup &&
                ai->followup->source >= 0 && ai->followup->source < board.grid.tile_count() &&
                board.tiles[ai->followup->source].force_country() == actor &&
                (ai->followup->kind == AiCommandKind::attack || ai->followup->kind == AiCommandKind::steady_attack) &&
                directive_targets_country_fog_safe(board, nation, visible, ai->followup->target, partner)) {
                ai->followup.reset();
            }
        }
        refresh_country_attack_cache(board, defs, actor);
    };
    clean_one(a, b);
    clean_one(b, a);
}

int initial_pair_trust(const CombatCountrySnapshot& ca, const CombatCountrySnapshot& cb) {
    if (ca.relationship_group == 4 || cb.relationship_group == 4) return 0;
    if (ca.relationship_group != cb.relationship_group) return -60;
    const auto is_pair = [&](std::string_view x, std::string_view y) {
        return (matches_code(ca, x) && matches_code(cb, y)) ||
               (matches_code(ca, y) && matches_code(cb, x));
    };
    if (is_pair("fra", "bav") || is_pair("fra", "koi") || is_pair("fra", "spa") || is_pair("fra", "ned")) return 60;
    if (is_pair("gbr", "aus") || is_pair("gbr", "rus") || is_pair("gbr", "por") || is_pair("gbr", "hai")) return 52;
    if (is_pair("gbr", "pie") || is_pair("gbr", "nap") || is_pair("aus", "rus")) return 45;
    return 35;
}

std::vector<StrategyRandom::BoundedFloorOption> doctrine_priors(const CombatSnapshot& board,
                                                                const CombatCountrySnapshot& nation, int country_id,
                                                                int owned_units = -1) {
    bool has_sea = false;
    int total_units = std::max(0, owned_units);
    for (int tile : nation.territory_order) {
        if (owned_units < 0 && board.tiles[tile].unit) ++total_units;
        if (board.tiles[tile].construction && board.tiles[tile].construction->type == 3) has_sea = true;
    }
    int push_w = 25;
    int def_w = 25;
    int mar_w = has_sea ? 25 : 10;
    int sup_w = 25;

    if (matches_code(nation, "fra") || matches_code(nation, "pru")) {
        push_w = 48;
        def_w = 18;
        mar_w = 14;
        sup_w = 20;
    } else if (matches_code(nation, "gbr") || matches_code(nation, "por") ||
               matches_code(nation, "den") || matches_code(nation, "spa")) {
        push_w = 16;
        def_w = 20;
        mar_w = 42;
        sup_w = 22;
    } else if (matches_code(nation, "aus") || matches_code(nation, "rus")) {
        push_w = 22;
        def_w = 34;
        mar_w = 10;
        sup_w = 34;
    } else if (matches_code(nation, "hai") || country_id == 31 || nation.territory_order.size() <= 14 ||
               total_units <= 5) {
        push_w = 18;
        def_w = 32;
        mar_w = has_sea ? 30 : 12;
        sup_w = 32;
    }

    return {
        {static_cast<int>(OpeningDoctrine::continental_push), push_w, true},
        {static_cast<int>(OpeningDoctrine::defensive_depth), def_w, true},
        {static_cast<int>(OpeningDoctrine::maritime_flank), mar_w, true},
        {static_cast<int>(OpeningDoctrine::coalition_support), sup_w, true},
    };
}

bool has_round_aid_transfer(const CombatSnapshot& board, int donor, int recipient, int round) {
    for (const auto& ev : board.diplomatic_events) {
        if (ev.round == round && (donor < 0 || ev.actor_a == donor) && ev.actor_b == recipient &&
            (ev.aid_transferred.money > 0 || ev.aid_transferred.industry > 0)) {
            return true;
        }
    }
    return false;
}

bool aid_already_settled_this_round(const CombatSnapshot& board, int donor, int recipient, int round) {
    return has_round_aid_transfer(board, donor, recipient, round);
}

bool recipient_aided_this_round(const CombatSnapshot& board, int recipient, int round) {
    return has_round_aid_transfer(board, -1, recipient, round);
}

struct CountryPowerSummary {
    int cities = 0;
    int threatened_cities = 0;
    int unit_strength = 0;
    int active_wars = 0;
    std::vector<int> city_tiles{};
    std::vector<int> unit_tiles{};
};

std::map<int, CountryPowerSummary> summarize_world_powers(const CombatSnapshot& board, const CombatDefinitions& defs,
                                                          int observer_country, int round) {
    const auto visible = compute_theater_visibility(board, defs, observer_country);
    const auto obs_it = board.countries.find(observer_country);
    std::map<int, CountryPowerSummary> stats;
    for (const auto& [id, nation] : board.countries) {
        (void)nation;
        auto& st = stats[id];
        if (country_is_defeated_unchecked(board, id)) continue;
        const bool full_intel =
            !board.city_industry || id == observer_country || countries_allied(board, observer_country, id);
        const bool dedup = !full_intel && (CandidateDecision::active(observer_country) ||
                                          defs.ai_ablation.operator_trial.contact_once(observer_country));
        std::set<std::uint64_t> seen;
        for (int tile : territory_and_posts(board, id)) {
            const auto& cell = board.tiles[tile];
            const bool directly_seen = full_intel || (static_cast<std::size_t>(tile) < visible.size() && visible[tile] > 0);
            if (cell.country == id && cell.construction && cell.construction->type != 4) {
                ++st.cities;
                st.city_tiles.push_back(tile);
                if (!directly_seen) {
                    st.unit_strength += epistemic_unobserved_site_threat(cell);
                }
            }
            if (directly_seen && cell.unit && cell.force_country() == id) {
                if (dedup && cell.unit->identity) seen.insert(cell.unit->identity);
                st.unit_tiles.push_back(tile);
                st.unit_strength += cell.unit->strength;
            }
        }
        if (!full_intel && obs_it != board.countries.end()) {
            for (const auto& [cid, last] : obs_it->second.observed_contacts) {
                // Diplomacy runs before this turn's contact refresh. A newly seen unit
                // cannot also threaten from its previous, now invisible, tile.
                if (last.owner != id || (dedup && seen.contains(cid))) continue;
                if (last.last_tile < 0 || static_cast<std::size_t>(last.last_tile) >= visible.size()) continue;
                if (visible[last.last_tile] > 0) continue;
                if (round - last.seen_round > 4) continue;
                const int age = std::max(1, round - last.seen_round);
                st.unit_strength += last.strength / (1 + age);
                st.unit_tiles.push_back(last.last_tile);
            }
        }
        for (const auto& [other_id, other] : board.countries) {
            (void)other;
            if (other_id == id || country_is_defeated_unchecked(board, other_id)) continue;
            if (countries_hostile(board, id, other_id)) ++st.active_wars;
        }
    }
    for (const auto& [id, nation] : board.countries) {
        (void)nation;
        auto& st = stats[id];
        for (int ctile : st.city_tiles) {
            bool near_foe = false;
            for (const auto& [foe_id, foe] : board.countries) {
                if (foe_id == id || !countries_hostile(board, id, foe_id)) continue;
                for (int ftile : stats.at(foe_id).unit_tiles) {
                    if (board.grid.distance(ctile, ftile) <= 4) {
                        near_foe = true;
                        break;
                    }
                }
                if (near_foe) break;
            }
            if (near_foe) ++st.threatened_cities;
        }
    }
    return stats;
}

int min_city_distance(const CombatSnapshot& board, const CountryPowerSummary& a, const CountryPowerSummary& b) {
    int best = std::numeric_limits<int>::max();
    for (int ta : a.city_tiles) {
        for (int tb : b.city_tiles) {
            best = std::min(best, board.grid.distance(ta, tb));
        }
    }
    return best;
}

int historical_alignment_affinity(const CombatCountrySnapshot& actor, const CombatCountrySnapshot& partner) {
    const auto is_pair = [&](std::string_view x, std::string_view y) {
        return (matches_code(actor, x) && matches_code(partner, y)) ||
               (matches_code(actor, y) && matches_code(partner, x));
    };
    if (is_pair("bav", "fra") || is_pair("sax", "fra") || is_pair("koi", "fra") || is_pair("ned", "fra") ||
        is_pair("spa", "fra")) {
        return 35;
    }
    if (is_pair("pru", "aus") || is_pair("pru", "rus") || is_pair("pru", "gbr") || is_pair("swe", "gbr") ||
        is_pair("swe", "rus") || is_pair("nap", "aus") || is_pair("nap", "gbr") || is_pair("pie", "aus")) {
        return 32;
    }
    if (is_pair("tur", "fra") || is_pair("per", "fra")) return 24;
    return 0;
}

} // namespace

const char* diplomatic_status_name(DiplomaticStatus status) {
    switch (status) {
    case DiplomaticStatus::war: return "war";
    case DiplomaticStatus::allied: return "allied";
    case DiplomaticStatus::military_access: return "military_access";
    case DiplomaticStatus::neutral: return "neutral";
    case DiplomaticStatus::truce: return "truce";
    }
    return "unknown";
}

const char* opening_doctrine_name(OpeningDoctrine doctrine) {
    switch (doctrine) {
    case OpeningDoctrine::balanced: return "balanced";
    case OpeningDoctrine::continental_push: return "continental_push";
    case OpeningDoctrine::defensive_depth: return "defensive_depth";
    case OpeningDoctrine::maritime_flank: return "maritime_flank";
    case OpeningDoctrine::coalition_support: return "coalition_support";
    }
    return "balanced";
}

void initialize_theater_diplomacy(CombatSnapshot& board, const CombatDefinitions& defs,
                                  const BattleRulesContext& battle, StrategyRandom& rng) {
    (void)defs;
    board.diplomacy.clear();
    std::vector<int> ids;
    ids.reserve(board.countries.size());
    for (const auto& [id, nation] : board.countries) {
        (void)nation;
        ids.push_back(id);
    }
    for (std::size_t i = 0; i < ids.size(); ++i) {
        for (std::size_t j = i + 1; j < ids.size(); ++j) {
            const int a = ids[i];
            const int b = ids[j];
            const auto& ca = board.countries.at(a);
            const auto& cb = board.countries.at(b);
            DiplomaticRelation rel{};
            if (ca.relationship_group == 4 || cb.relationship_group == 4) {
                rel.status = DiplomaticStatus::neutral;
            } else if (ca.relationship_group == cb.relationship_group) {
                rel.status = DiplomaticStatus::allied;
            } else {
                rel.status = DiplomaticStatus::war;
            }
            rel.since_round = std::max(1, battle.round);
            rel.trust = initial_pair_trust(ca, cb);
            board.diplomacy.emplace(DiplomaticPairKey{a, b}, rel);
        }
    }

    for (auto& [id, nation] : board.countries) {
        const auto options = doctrine_priors(board, nation, id);
        const int chosen_doc = rng.choose_with_bounded_floor(options, 80);
        nation.opening_doctrine = chosen_doc >= 0 ? static_cast<OpeningDoctrine>(chosen_doc) : OpeningDoctrine::balanced;
        if (const auto ov = defs.ai_ablation.seat_style_overrides.find(id);
            ov != defs.ai_ablation.seat_style_overrides.end() && ov->second.forced_doctrine) {
            nation.opening_doctrine = *ov->second.forced_doctrine;
        }
        nation.doctrine_committed_round = std::max(1, battle.round);

        std::map<int, int> sector_weights;
        for (int tile : nation.territory_order) {
            const auto& cell = board.tiles[tile];
            if (!cell.unit && !cell.construction) continue;
            const int sec = cell.unit && cell.unit->command_sector >= 0 ? cell.unit->command_sector : site_sector(board, tile);
            if (sec < 0) continue;
            if (!nation.ai_controlled && sec == board.player_sector) continue;
            sector_weights[sec] += (cell.unit ? cell.unit->strength / 10 : 12);
        }
        std::vector<StrategyRandom::BoundedFloorOption> sec_opts;
        for (const auto& [sec, w] : sector_weights) {
            sec_opts.push_back({sec, std::max(10, w), true});
        }
        nation.strategic_bias_sector =
            sec_opts.empty() ? -1 : rng.choose_with_bounded_floor(sec_opts, 120);
    }
}

bool apply_diplomatic_change(CombatSnapshot& board, const CombatDefinitions& defs, AiExecutionState* ai, int a, int b,
                             DiplomaticStatus new_status, int round, std::string reason, int expires_round) {
    if (a == b || !board.countries.contains(a) || !board.countries.contains(b)) return false;
    const auto old_status = diplomatic_status(board, a, b);
    const auto key = make_diplomatic_key(a, b);
    const auto existing = board.diplomacy.find(key);
    if (old_status == new_status && existing != board.diplomacy.end() && existing->second.expires_round == expires_round) {
        return false;
    }
    auto& rel = board.diplomacy[key];

    rel.status = new_status;
    rel.since_round = round;
    rel.expires_round = expires_round;
    if (new_status == DiplomaticStatus::allied) {
        rel.trust = std::clamp(rel.trust + 25, -100, 100);
    } else if (new_status == DiplomaticStatus::war) {
        rel.trust = std::clamp(rel.trust - 50, -100, 100);
        rel.aid_commitment = {};
        rel.aid_donor = -1;
        rel.aid_recipient = -1;
        rel.aid_until_round = 0;
        // Multilateral reputational sanctioning (Kramar et al. 2022; Bakhtin et al. ICLR 2023 Diplodocus):
        // opportunistic aggression against `b` erodes trust with `b`'s active allies (`c`), deterring unchecked predation.
        if (old_status != DiplomaticStatus::war && reason == "autonomous_war_declaration") {
            for (const auto& [cid, cnation] : board.countries) {
                (void)cnation;
                if (cid == a || cid == b || country_is_defeated_unchecked(board, cid)) continue;
                if (countries_allied(board, cid, b) && !countries_allied(board, cid, a)) {
                    auto& third_rel = board.diplomacy[make_diplomatic_key(a, cid)];
                    third_rel.trust = std::clamp(third_rel.trust - 16, -100, 100);
                }
            }
        }
    } else if (new_status == DiplomaticStatus::truce || new_status == DiplomaticStatus::neutral) {
        rel.aid_commitment = {};
        rel.aid_donor = -1;
        rel.aid_recipient = -1;
        rel.aid_until_round = 0;
    }

    if (old_status == DiplomaticStatus::war && new_status != DiplomaticStatus::war) {
        purge_invalidated_war_plans(board, defs, ai, a, b);
    } else if (old_status != new_status) {
        refresh_country_attack_cache(board, defs, a);
        refresh_country_attack_cache(board, defs, b);
    }
    board.diplomatic_events.push_back(DiplomaticEvent{
        round, a, b, old_status, new_status, ResourceAmounts{}, std::move(reason)});
    return true;
}

static ResourceAmounts receivable_aid(const ResourceAmounts& held, ResourceAmounts amount) {
    amount.money = std::min(amount.money, std::max(0, 9999 - held.money));
    amount.industry = std::min(amount.industry, std::max(0, 9999 - held.industry));
    return amount;
}

bool grant_diplomatic_aid(CombatSnapshot& board, int donor, int recipient, ResourceAmounts amount, int round,
                          int duration_rounds, std::string reason) {
    if (donor == recipient || !board.countries.contains(donor) || !board.countries.contains(recipient)) return false;
    if (CandidateDecision::active(donor) &&
        (country_is_defeated_unchecked(board, donor) || country_is_defeated_unchecked(board, recipient))) return false;
    if (amount.money < 0 || amount.industry < 0 || (amount.money == 0 && amount.industry == 0)) return false;
    if (uses_theater_diplomacy(board) && !countries_can_pass(board, donor, recipient)) return false;
    if (!uses_theater_diplomacy(board) && !countries_allied(board, donor, recipient)) return false;

    auto& donor_nation = board.countries.at(donor);
    auto& rec_nation = board.countries.at(recipient);
    amount = receivable_aid(rec_nation.resources, amount);
    if (amount.money == 0 && amount.industry == 0) return false;

    const ResourceAmounts res_free = national_reserve(board, donor);
    std::int64_t trimmable_money = res_free.money;
    std::int64_t trimmable_ind = res_free.industry;
    for (const auto& [sec, budget] : donor_nation.sector_budgets) {
        if (!donor_nation.ai_controlled && sec == board.player_sector) continue;
        trimmable_money += budget.money;
        trimmable_ind += budget.industry;
    }
    if (trimmable_money < amount.money || trimmable_ind < amount.industry) return false;

    int rem_money = std::max(0, amount.money - res_free.money);
    int rem_ind = std::max(0, amount.industry - res_free.industry);
    if (rem_money > 0 || rem_ind > 0) {
        std::vector<int> donor_sectors;
        for (const auto& [sec, budget] : donor_nation.sector_budgets) {
            (void)budget;
            if (!donor_nation.ai_controlled && sec == board.player_sector) continue;
            donor_sectors.push_back(sec);
        }
        std::sort(donor_sectors.begin(), donor_sectors.end(), [&](int x, int y) {
            return donor_nation.sector_budgets.at(x).money + donor_nation.sector_budgets.at(x).industry >
                   donor_nation.sector_budgets.at(y).money + donor_nation.sector_budgets.at(y).industry;
        });
        for (int sec : donor_sectors) {
            auto& b = donor_nation.sector_budgets.at(sec);
            const int take_m = std::min(rem_money, b.money);
            const int take_i = std::min(rem_ind, b.industry);
            b.money -= take_m;
            b.industry -= take_i;
            rem_money -= take_m;
            rem_ind -= take_i;
        }
        if (rem_money > 0 || rem_ind > 0) return false;
    }

    donor_nation.resources.money -= amount.money;
    donor_nation.resources.industry -= amount.industry;

    rec_nation.resources.money += amount.money;
    rec_nation.resources.industry += amount.industry;
    const int rec_sec = focus_sector_for(board, recipient);
    if (rec_sec >= 0) {
        auto& rb = rec_nation.sector_budgets[rec_sec];
        rb.money += amount.money;
        rb.industry += amount.industry;
        rec_nation.support_sector = rec_sec;
    }

    const auto key = make_diplomatic_key(donor, recipient);
    auto& rel = board.diplomacy[key];
    if (rel.status == DiplomaticStatus::neutral) {
        // Initialize if test called grant_diplomatic_aid before initialize_theater_diplomacy.
        rel.status = DiplomaticStatus::allied;
        rel.since_round = round;
    }
    rel.trust = std::clamp(rel.trust + 8, -100, 100);
    const int prior_donor = rel.aid_donor;
    const int prior_recipient = rel.aid_recipient;
    rel.aid_donor = donor;
    rel.aid_recipient = recipient;
    rel.aid_commitment = amount;
    if (duration_rounds > 0) {
        const int new_until = round + duration_rounds - 1;
        rel.aid_until_round =
            (prior_donor == donor && prior_recipient == recipient) ? std::max(rel.aid_until_round, new_until) : new_until;
    } else if (rel.aid_until_round <= 0) {
        rel.aid_until_round = round;
    }

    board.diplomatic_events.push_back(DiplomaticEvent{
        round, donor, recipient, rel.status, rel.status, amount, reason});

    record_war_merit(board, MeritEntry{
        round, donor, -1, 0, MeritEventKind::allied_support, rec_sec, 12,
        "aid:" + std::to_string(donor) + ":" + std::to_string(recipient) + ":" + std::to_string(round),
        rec_sec, recipient, -1});
    return true;
}

void evaluate_theater_diplomacy(CombatSnapshot& board, const CombatDefinitions& defs, const BattleRulesContext& battle,
                                int country, StrategyRandom* rng, AiExecutionState* ai) {
    if (!uses_theater_diplomacy(board) || !board.countries.contains(country)) return;
    if (country_is_defeated_unchecked(board, country)) return;
    const auto& nation = board.countries.at(country);

    // 1. Expire completed truces and expired subsidy pledges cleanly.
    std::vector<std::pair<DiplomaticPairKey, int>> to_neutralize;
    std::vector<std::tuple<int, int, ResourceAmounts>> due_subsidies;
    bool cleared_aid_for_donor = false;
    for (auto& [key, rel] : board.diplomacy) {
        if (rel.status == DiplomaticStatus::truce && rel.expires_round > 0 && battle.round >= rel.expires_round) {
            to_neutralize.emplace_back(key, rel.expires_round);
        }
        // Defeat invalidates the pledge before it can block a fresh decision.
        // A landless ally with a surviving expedition can still collect.
        const bool cancelled = rel.aid_donor == country && rel.aid_recipient >= 0 &&
            CandidateDecision::active(country) && country_is_defeated_unchecked(board, rel.aid_recipient);
        if (cancelled || (rel.aid_until_round > 0 && battle.round > rel.aid_until_round)) {
            if (!cancelled && rel.aid_donor == country) cleared_aid_for_donor = true;
            rel.aid_commitment = {};
            rel.aid_donor = -1;
            rel.aid_recipient = -1;
            rel.aid_until_round = 0;
        } else if (rel.aid_donor == country && rel.aid_recipient >= 0 &&
                   (rel.aid_commitment.money > 0 || rel.aid_commitment.industry > 0) &&
                   battle.round <= rel.aid_until_round &&
                   !aid_already_settled_this_round(board, country, rel.aid_recipient, battle.round)) {
            due_subsidies.emplace_back(rel.aid_donor, rel.aid_recipient, rel.aid_commitment);
        }
    }
    for (const auto& [key, exp_round] : to_neutralize) {
        (void)exp_round;
        apply_diplomatic_change(board, defs, ai, key.a, key.b, DiplomaticStatus::neutral, battle.round,
                                "truce_expired", 0);
    }
    for (const auto& [d, r, amt] : due_subsidies) {
        grant_diplomatic_aid(board, d, r, amt, battle.round, 0, "recurring_coalition_subsidy");
    }
    // Expired records are purged globally by the first country to act. In the
    // donor trial, this bookkeeping order must not veto a new AI decision.
    const bool reconsider = nation.ai_controlled && defs.ai_ablation.operator_trial.reconsider_aid(country);
    const bool skip_new_aid = !due_subsidies.empty() || (cleared_aid_for_donor && !reconsider);

    if (nation.morale_pressure > 0 || !rng) return;

    const auto power_stats = summarize_world_powers(board, defs, country, battle.round);
    const auto& self_stats = power_stats.at(country);

    // Epochal bounded-floor strategic re-anchoring (V3.2 §5.2-5.3): keep historical dice alive across long wars
    // when a nation's initial bias sector becomes inactive or a 15-round strategic epoch elapses.
    if (battle.round >= 4) {
        auto& mutable_nation = board.countries.at(country);
        std::map<int, int> sector_weights;
        for (int tile : territory_and_posts(board, country)) {
            const auto& cell = board.tiles[tile];
            const bool own_unit = cell.unit && cell.force_country() == country;
            const bool own_site = cell.country == country && cell.construction && cell.construction->type != 4;
            if (!own_unit && !own_site) continue;
            const int sec =
                own_unit && cell.unit->command_sector >= 0 ? cell.unit->command_sector : site_sector(board, tile);
            if (sec < 0) continue;
            if (!mutable_nation.ai_controlled && sec == board.player_sector) continue;
            sector_weights[sec] += (own_unit ? std::max(8, cell.unit->strength / 10) : 12);
        }
        const bool stale_bias =
            mutable_nation.strategic_bias_sector >= 0 && !sector_weights.contains(mutable_nation.strategic_bias_sector);
        const bool epoch_elapsed = battle.round - mutable_nation.doctrine_committed_round >= 15;
        if ((stale_bias || epoch_elapsed) && !sector_weights.empty()) {
            // Self intelligence already includes our units abroad and excludes guests.
            const int units = (CandidateDecision::active(country) || defs.ai_ablation.operator_trial.own_forces(country))
                ? static_cast<int>(self_stats.unit_tiles.size()) : -1;
            auto doc_opts = doctrine_priors(board, mutable_nation, country, units);
            for (auto& opt : doc_opts) {
                if (opt.id == static_cast<int>(OpeningDoctrine::defensive_depth) && self_stats.threatened_cities >= 2) {
                    opt.weight += 24;
                } else if (opt.id == static_cast<int>(OpeningDoctrine::continental_push) &&
                           self_stats.threatened_cities == 0 && self_stats.active_wars >= 1) {
                    opt.weight += 16;
                }
            }
            const int next_doc = rng->choose_with_bounded_floor(doc_opts, 80);
            const auto ov_it = defs.ai_ablation.seat_style_overrides.find(country);
            const bool lock_doc = ov_it != defs.ai_ablation.seat_style_overrides.end() && ov_it->second.lock_profile;
            if (!lock_doc && next_doc >= 0) mutable_nation.opening_doctrine = static_cast<OpeningDoctrine>(next_doc);
            else if (ov_it != defs.ai_ablation.seat_style_overrides.end() && ov_it->second.forced_doctrine) {
                mutable_nation.opening_doctrine = *ov_it->second.forced_doctrine;
            }
            std::vector<StrategyRandom::BoundedFloorOption> sec_opts;
            for (const auto& [sec, w] : sector_weights) {
                sec_opts.push_back({sec, std::max(10, w), true});
            }
            mutable_nation.strategic_bias_sector = rng->choose_with_bounded_floor(sec_opts, 120);
            mutable_nation.doctrine_committed_round = battle.round;
        }
    }
    int total_world_cities = 0;
    int hegemon_id = -1;
    int hegemon_cities = 0;
    for (const auto& [pid, pstats] : power_stats) {
        total_world_cities += pstats.cities;
        if (pstats.cities > hegemon_cities) {
            hegemon_cities = pstats.cities;
            hegemon_id = pid;
        }
    }
    const bool world_has_hegemon = total_world_cities >= 10 && hegemon_cities * 100 >= total_world_cities * 40;
    const bool unification = battle.entry_mode == ConquestEntryMode::global_conquest ||
        (battle.entry_mode == ConquestEntryMode::hegemony_objectives && battle.hegemony.continuing_after_victory);
    const bool peaceful_endgame = unification && std::none_of(power_stats.begin(), power_stats.end(),
        [](const auto& entry) { return entry.second.active_wars > 0; });
    const bool regional_unification_break =
        unification && self_stats.active_wars == 0 &&
        self_stats.unit_strength >= 400 && self_stats.cities >= 6;
    const auto style_prof = resolve_doctrine_profile(defs, board.countries.at(country), country);

    // 2. Credible coalition aid when an AI power holds surplus and shares a war with a pressured minor or besieged major ally.
    const ResourceAmounts free_res = national_reserve(board, country);
    const auto& curr_nation = board.countries.at(country);
    ResourceAmounts sec_reserve{};
    for (const auto& [sec, budget] : curr_nation.sector_budgets) {
        if (!curr_nation.ai_controlled && sec == board.player_sector) continue;
        sec_reserve.money += budget.money / 4;
        sec_reserve.industry += budget.industry / 4;
    }
    const ResourceAmounts affordable{
        free_res.money + sec_reserve.money,
        free_res.industry + sec_reserve.industry,
        0};
    if (!skip_new_aid && curr_nation.resources.money >= 160 && curr_nation.resources.industry >= 55 &&
        affordable.money >= 18 && affordable.industry >= 5) {
        std::vector<StrategyRandom::BoundedFloorOption> ally_options;
        std::map<int, ResourceAmounts> offers;
        for (const auto& [other_id, other] : board.countries) {
            if (other_id == country || country_is_defeated_unchecked(board, other_id)) continue;
            if (!countries_allied(board, country, other_id)) continue;
            const auto key = make_diplomatic_key(country, other_id);
            const auto rel_it = board.diplomacy.find(key);
            if (rel_it == board.diplomacy.end() || rel_it->second.trust < 30) continue;
            if (rel_it->second.aid_until_round >= battle.round) continue;
            if (aid_already_settled_this_round(board, country, other_id, battle.round)) continue;
            if (recipient_aided_this_round(board, other_id, battle.round)) continue;
            if (curr_nation.ai_controlled && defs.ai_ablation.operator_trial.aid_capacity(country)) {
                // Do not spend a strategy draw or end diplomacy with a zero-value grant.
                const auto room = receivable_aid(other.resources, affordable);
                if (!room.money && !room.industry) continue;
            }

            const auto& other_stats = power_stats.at(other_id);
            const bool pressured_minor =
                (other.morale_pressure > 0 || other.resources.money < 120 || other.resources.industry < 50 ||
                 other_stats.threatened_cities >= 1) &&
                other.territory_order.size() <= 24;
            const bool besieged_ally =
                other_stats.threatened_cities >= 2 || other.morale_pressure > 0 ||
                (other_stats.cities <= 22 && other.resources.money < 260 && other_stats.active_wars >= 1);
            if (!pressured_minor && !besieged_ally) continue;

            // Require at least one shared active war enemy so support serves real coalition strategy.
            bool shared_war = false;
            for (const auto& [foe_id, foe] : board.countries) {
                (void)foe;
                if (country_is_defeated_unchecked(board, foe_id)) continue;
                if (countries_hostile(board, country, foe_id) && countries_hostile(board, other_id, foe_id)) {
                    shared_war = true;
                    break;
                }
            }
            if (!shared_war) continue;

            int weight = other.resources.money < 100 ? 115 : (other_stats.threatened_cities >= 2 ? 95 : 42);
            if (other.territory_order.size() <= 12) weight += 25;
            if (rel_it->second.trust >= 40) weight += 18;
            if (curr_nation.opening_doctrine == OpeningDoctrine::coalition_support) weight += 25;
            weight = std::max(1, (weight * style_prof.coalition_aid_priority) / 100);
            ally_options.push_back({other_id, weight, true});
            offers[other_id] = {
                std::min(affordable.money, std::min(34, std::max(20, free_res.money))),
                std::min(affordable.industry, std::min(12, std::max(6, free_res.industry))),
                0};
        }
        if (!ally_options.empty()) {
            ally_options.push_back({-1, 40, true}); // keep national reserve option via bounded-floor dice
            const int target_ally = rng->choose_with_bounded_floor(ally_options, 80);
            if (target_ally >= 0 && offers.contains(target_ally)) {
                grant_diplomatic_aid(board, country, target_ally, offers.at(target_ally), battle.round, 2,
                                     "coalition_relief_subsidy");
                return;
            }
        }
    }

    // 3. Autonomous AI diplomatic transitions from Round 3+ (alignment, opportunistic war, exhaustion truce).
    if (battle.round < 3 || (self_stats.cities <= 0 && !peaceful_endgame)) return;

    auto shares_active_war_enemy = [&](int other_id) {
        for (const auto& [foe_id, foe] : board.countries) {
            (void)foe;
            if (country_is_defeated_unchecked(board, foe_id)) continue;
            if (countries_hostile(board, country, foe_id) && countries_hostile(board, other_id, foe_id)) {
                return true;
            }
        }
        return false;
    };

    bool has_neutral_neighbor_14 = false;
    if (regional_unification_break && !peaceful_endgame) {
        for (const auto& [other_id, other] : board.countries) {
            (void)other;
            if (other_id == country || country_is_defeated_unchecked(board, other_id)) continue;
            const auto& other_stats = power_stats.at(other_id);
            if (other_stats.cities <= 0) continue;
            const auto rel_it = board.diplomacy.find(make_diplomatic_key(country, other_id));
            const DiplomaticRelation rel = rel_it != board.diplomacy.end() ? rel_it->second : DiplomaticRelation{};
            if (rel.status == DiplomaticStatus::neutral &&
                min_city_distance(board, self_stats, other_stats) <= 14) {
                has_neutral_neighbor_14 = true;
                break;
            }
        }
    }

    struct StatusAction {
        int code = -1;
        int partner = -1;
        DiplomaticStatus next_status = DiplomaticStatus::neutral;
        int expires_round = 0;
        std::string reason{};
        int weight = 0;
    };
    std::vector<StatusAction> actions;
    std::vector<StrategyRandom::BoundedFloorOption> status_options;
    int next_code = 1;

    for (const auto& [other_id, other] : board.countries) {
        if (other_id == country || country_is_defeated_unchecked(board, other_id)) continue;
        const auto& other_stats = power_stats.at(other_id);
        const int city_dist = min_city_distance(board, self_stats, other_stats);
        const auto key = make_diplomatic_key(country, other_id);
        const auto rel_it = board.diplomacy.find(key);
        const DiplomaticRelation rel = rel_it != board.diplomacy.end() ? rel_it->second : DiplomaticRelation{};

        if (peaceful_endgame) {
            // A sovereign government may pursue unification after its common enemies are gone.
            // An active pledge or truce remains binding. Ending access and declaring war are
            // separate national decisions, and neither decision transfers territory.
            if (rel.status == DiplomaticStatus::truce || battle.round - rel.since_round < 2 ||
                (rel.aid_until_round > 0 && rel.aid_until_round >= battle.round) || self_stats.unit_strength <= 0)
                continue;
            const bool leaving_pact = rel.status == DiplomaticStatus::allied ||
                                      rel.status == DiplomaticStatus::military_access;
            if (!leaving_pact && rel.status != DiplomaticStatus::neutral) continue;
            if (leaving_pact && shares_active_war_enemy(other_id)) continue;
            const int relative_force = self_stats.unit_strength >= other_stats.unit_strength ? 24 : 0;
            const int proximity = city_dist <= 12 ? 16 : 0;
            const int ambition = curr_nation.opening_doctrine == OpeningDoctrine::continental_push ? 18 : 0;
            const int affinity = historical_alignment_affinity(curr_nation, other);
            int weight = std::max(1, 30 + relative_force + proximity + ambition - rel.trust / 2 - affinity / 2);
            weight = std::max(1, (weight * style_prof.offense_tempo) / 100);
            actions.push_back({next_code, other_id, leaving_pact ? DiplomaticStatus::neutral : DiplomaticStatus::war,
                               0, leaving_pact ? "unification_pact_ended" : "unification_war_declared", weight});
            status_options.push_back({next_code++, weight, true});
            continue;
        }
        if (other_stats.cities <= 0) continue;

        if (rel.status == DiplomaticStatus::neutral && city_dist <= 18) {
            // 3a. Neutral alignment: grant military access to nearby beleaguered belligerent or anti-hegemon partner.
            const int affinity = historical_alignment_affinity(curr_nation, other);
            const bool fighting_hegemon = world_has_hegemon && hegemon_id != country && hegemon_id != other_id &&
                                          countries_hostile(board, other_id, hegemon_id);
            const bool fighting_mutual_rival = [&]() {
                for (const auto& [rival_id, rival_stats] : power_stats) {
                    if (rival_id == country || rival_id == other_id || rival_stats.cities <= 0) continue;
                    if (!countries_hostile(board, other_id, rival_id)) continue;
                    if ((rival_stats.cities >= 16 || rival_stats.threatened_cities >= 1) &&
                        min_city_distance(board, self_stats, rival_stats) <= 16) {
                        return true;
                    }
                }
                return false;
            }();
            const bool allow_neutral_alignment =
                !(regional_unification_break && other_stats.active_wars == 0 && !fighting_hegemon);
            if (allow_neutral_alignment &&
                ((city_dist <= 15 && (affinity > 0 || (other_stats.active_wars > 0 && (fighting_mutual_rival || other_stats.threatened_cities >= 2)))) ||
                 fighting_hegemon)) {
                int w = 18 + affinity + (other_stats.threatened_cities >= 2 ? 22 : 0) +
                        (fighting_hegemon ? 28 : 0) +
                        (curr_nation.opening_doctrine == OpeningDoctrine::coalition_support ? 16 : 0);
                w = std::max(1, (w * style_prof.coalition_aid_priority) / 100);
                actions.push_back({next_code, other_id, DiplomaticStatus::military_access, 0,
                                   "coalition_alignment_access", w});
                status_options.push_back({next_code++, w, true});
            }

            // 3b. Opportunistic / balance-of-power war declaration against surging or exposed neighbor,
            // plus regional unification breakout when a major power is peace-locked in global unification mode.
            bool queued_war = false;
            if (self_stats.active_wars <= 1 && self_stats.unit_strength >= 200 && self_stats.cities >= 3 &&
                city_dist <= 12 && other_stats.active_wars >= 1) {
                bool attacks_friend = false;
                for (const auto& [ally_id, ally_stats] : power_stats) {
                    if (ally_id == country || ally_id == other_id || ally_stats.cities <= 0) continue;
                    if (countries_can_pass(board, country, ally_id) && countries_hostile(board, ally_id, other_id)) {
                        attacks_friend = true;
                        break;
                    }
                }
                const bool is_hegemon = world_has_hegemon && other_id == hegemon_id && rel.trust <= 15;
                const bool surging_threat = (other_stats.cities >= 18 && rel.trust <= 10) || is_hegemon;
                const bool exposed_push =
                    other_stats.active_wars >= 2 && curr_nation.opening_doctrine == OpeningDoctrine::continental_push;
                if (attacks_friend || surging_threat || exposed_push) {
                    int w = 14 + (attacks_friend ? 34 : 0) + (surging_threat ? 22 : 0) +
                            (is_hegemon ? 20 : 0) + (exposed_push ? 18 : 0);
                    w = std::max(1, (w * style_prof.offense_tempo) / 100);
                    actions.push_back({next_code, other_id, DiplomaticStatus::war, 0,
                                       "autonomous_war_declaration", w});
                    status_options.push_back({next_code++, w, true});
                    queued_war = true;
                }
            }
            if (!queued_war && regional_unification_break &&
                battle.round - rel.since_round >= 6 &&
                (rel.aid_until_round <= 0 || rel.aid_until_round < battle.round) &&
                city_dist <= 14 && rel.trust <= 25) {
                const int relative_force = self_stats.unit_strength >= other_stats.unit_strength ? 24 : 8;
                const int proximity = city_dist <= 10 ? 18 : 8;
                const int ambition = curr_nation.opening_doctrine == OpeningDoctrine::continental_push ? 18 : 0;
                int w = std::max(1, 24 + relative_force + proximity + ambition - rel.trust / 2);
                w = std::max(1, (w * style_prof.offense_tempo) / 100);
                actions.push_back({next_code, other_id, DiplomaticStatus::war, 0,
                                   "regional_unification_war", w});
                status_options.push_back({next_code++, w, true});
            }
        } else if ((rel.status == DiplomaticStatus::allied || rel.status == DiplomaticStatus::military_access) &&
                   regional_unification_break && !has_neutral_neighbor_14 && !shares_active_war_enemy(other_id) &&
                   battle.round - rel.since_round >= 6 &&
                   (rel.aid_until_round <= 0 || rel.aid_until_round < battle.round) &&
                   city_dist <= 16) {
            // Regional unification realignment: end redundant pact only when peace-locked (`active_wars == 0`),
            // no neutral neighbors remain within reach, zero shared active war enemies, and no active aid pledge.
            // Never transfers territory — future conquest requires an explicit separate war declaration & occupation.
            const int relative_force = self_stats.unit_strength >= other_stats.unit_strength ? 22 : 6;
            const int proximity = city_dist <= 10 ? 16 : 8;
            const int affinity = historical_alignment_affinity(curr_nation, other);
            int w = std::max(1, 26 + relative_force + proximity - rel.trust / 2 - affinity / 2);
            w = std::max(1, (w * style_prof.offense_tempo) / 100);
            actions.push_back({next_code, other_id, DiplomaticStatus::neutral, 0,
                               "unification_pact_ended", w});
            status_options.push_back({next_code++, w, true});
        } else if (rel.status == DiplomaticStatus::military_access && city_dist <= 18 && rel.trust >= 10) {
            // 3c. Deepen military access into full defensive alliance (including balance-of-power coalition).
            const int affinity = historical_alignment_affinity(curr_nation, other);
            const bool fighting_hegemon = world_has_hegemon && hegemon_id != country && hegemon_id != other_id &&
                                          countries_hostile(board, other_id, hegemon_id);
            if ((city_dist <= 16 && (affinity > 0 || other_stats.active_wars > 0)) || fighting_hegemon) {
                int w = 22 + affinity / 2 + (fighting_hegemon ? 24 : 0) +
                        (curr_nation.opening_doctrine == OpeningDoctrine::coalition_support ? 18 : 0);
                w = std::max(1, (w * style_prof.coalition_aid_priority) / 100);
                actions.push_back({next_code, other_id, DiplomaticStatus::allied, 0,
                                   "coalition_alliance_formed", w});
                status_options.push_back({next_code++, w, true});
            }
        } else if (rel.status == DiplomaticStatus::war && nation.ai_controlled && other.ai_controlled) {
            // 3d. Pragmatic multi-front exhaustion truce (strictly AI vs AI; never overrides human player's war).
            const bool overextended = self_stats.active_wars >= 2 &&
                                      (self_stats.threatened_cities >= 2 || self_stats.cities <= 6);
            const bool secondary_foe = city_dist >= 8 || other_stats.active_wars >= 2;
            if (overextended && secondary_foe && battle.round - rel.since_round >= 3) {
                int w = 24 + (self_stats.threatened_cities * 10);
                actions.push_back({next_code, other_id, DiplomaticStatus::truce, battle.round + 5,
                                   "exhaustion_truce", w});
                status_options.push_back({next_code++, w, true});
            }
        }
    }

    if (!status_options.empty()) {
        status_options.push_back({0, 115, true}); // measured geopolitical restraint baseline
        const int chosen_code = rng->choose_with_bounded_floor(status_options, 85);
        for (const auto& act : actions) {
            if (act.code == chosen_code) {
                apply_diplomatic_change(board, defs, ai, country, act.partner, act.next_status, battle.round,
                                        act.reason, act.expires_round);
                break;
            }
        }
    }
}

} // namespace ew4::rules
