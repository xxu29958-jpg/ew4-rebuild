#include "rules/theater_joint_internal.hpp"
#include "rules/ai_coastal.hpp"
#include "rules/city_simulation.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_influence.hpp"
#include "rules/attack_targets.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/country_turn.hpp"
#include "rules/field_supply.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/movement.hpp"
#include "rules/theater_diplomacy.hpp"
#include "rules/unit_turn.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace ew4::rules::theater_joint_detail {

bool populate_sector_scsa_subfronts(const CombatSnapshot& board, const CombatDefinitions& defs,
                                    const BattleRulesContext& battle, int country,
                                    const std::vector<std::uint8_t>& visible, const std::vector<int>& land_comp,
                                    const SeaTopology& sea_topo,
                                    const std::vector<OwnUnitEntity>& sec_own_units,
                                    const std::vector<FriendlyCityEntity>& sec_cities,
                                    const std::vector<EnemyUnitEntity>& sec_enemies,
                                    const std::vector<ScoredTargetEntity>& sec_targets,
                                    const std::vector<ScsaAlliedUnit>& sec_allies, ReachabilityCache& routes,
                                    SectorData& sec, bool split_player_sector) {
    const ScsaSectorInput in{
        sec.summary.sector,
        sec.summary.intel_confidence,
        sec.summary.player_owned && !split_player_sector,
        sec.has_interrupted_link,
        sec.interrupted_link_tile,
        sec.national_shortage,
    };
    auto res = partition_sector_scsa_subfronts(board, defs, battle, country, visible, land_comp, in, sec_own_units,
                                               sec_cities, sec_enemies, sec_targets, sec_allies, &routes, &sea_topo);
    sec.summary.subfront_count = res.subfront_count;
    sec.summary.primary_subfront = res.primary_subfront;
    sec.summary.subfronts = res.subfronts;
    sec.subfront_isolated_units = res.isolated_units;
    sec.subfront_owned_cities = res.owned_cities;
    sec.subfront_target_unobserved_prior = res.target_unobserved_prior;
    sec.subfront_own_unit_ids = std::move(res.own_unit_ids);
    sec.subfront_visible_enemy_ids = std::move(res.visible_enemy_ids);

    // Align sector directive anchor & rearward depth fallback to primary_subfront!
    // When a large multi-subfront theater (e.g. Rhine-Danube + Southern France) has an undefended minor rear
    // subfront facing a secondary threat while the main army (>= 2x own strength) is on an active offensive
    // and no national capital is endangered, keep the sector primary axis on the main offensive force rather
    // than pulling the entire theater's main army off its front.
    if (sec.summary.subfront_count == 2) {
        int pri_idx = sec.summary.primary_subfront;
        const int alt_idx = 1 - pri_idx;
        const auto& sf_pri = sec.summary.subfronts[static_cast<std::size_t>(pri_idx)];
        const auto& sf_alt = sec.summary.subfronts[static_cast<std::size_t>(alt_idx)];
        const bool pri_is_capital =
            sf_pri.best_defend_city >= 0 && board.tiles[sf_pri.best_defend_city].construction &&
            board.tiles[sf_pri.best_defend_city].construction->capital_id >= 0;
        if (sf_pri.suggested_mission == FrontMission::defend && !pri_is_capital &&
            sf_pri.own_units == 0 && sf_alt.suggested_mission == FrontMission::advance &&
            sf_alt.target_tile >= 0 && sf_alt.own_units >= 4 && sf_alt.own_strength >= 600) {
            pri_idx = alt_idx;
            sec.summary.primary_subfront = pri_idx;
        }
    }
    const auto& pri = sec.summary.subfronts[static_cast<std::size_t>(sec.summary.primary_subfront)];
    if (sec.summary.subfront_count == 2) {
        sec.summary.suggested_mission = pri.suggested_mission;
        if (pri.suggested_mission == FrontMission::restore_supply && sec.interrupted_link_tile >= 0) {
            sec.summary.target_tile = sec.interrupted_link_tile;
        } else if (pri.suggested_mission == FrontMission::defend && pri.best_defend_city >= 0) {
            sec.summary.target_tile = pri.best_defend_city;
            sec.best_defend_city = pri.best_defend_city;
        } else if (pri.suggested_mission == FrontMission::advance && pri.target_tile >= 0) {
            sec.summary.target_tile = pri.target_tile;
            sec.best_attack_target = pri.target_tile;
        } else if (pri.key_city_tile >= 0) {
            sec.summary.target_tile = pri.key_city_tile;
        }
        if (pri.key_city_tile >= 0) sec.summary.key_city = pri.key_city_tile;
        sec.summary.urgency = std::max(sec.summary.urgency, pri.urgency);
    }
    if (!defs.ai_ablation.legacy_eval(country) && !defs.ai_ablation.lanchester_uncalibrated(country)) {
        sec.depth_fallback_tile = pri.geometry.depth_fallback_tile;
        if (pri.geometry.strategic_depth_hexes < 2 || pri.geometry.fallback_corridor_width < 2 ||
            pri.geometry.depth_fallback_tile < 0) {
            sec.depth_fallback_value = 0;
        } else if (sec.depth_fallback_value <= 0) {
            sec.depth_fallback_value = std::min(40, pri.geometry.strategic_depth_hexes * 8);
        }
    }
    return res.filtered_disconnected_enemy;
}


std::vector<ReserveUnit> collect_reserve_pool(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                              const std::vector<std::uint8_t>& visible,
                                              const std::map<int, TheaterDirective>& prior_directives) {
    const auto& nation = board.countries.at(country);
    const bool protect_human_sector = !nation.ai_controlled && board.player_sector >= 0;
    std::set<std::uint64_t> previously_assigned;
    for (const auto& [sector, directive] : prior_directives) {
        (void)sector;
        for (const auto id : directive.assigned_reserves) previously_assigned.insert(id);
    }

    std::vector<int> enemy_tiles;
    for (int tile = 0; tile < board.grid.tile_count(); ++tile) {
        if (!visible[tile]) continue;
        const auto& cell = board.tiles[tile];
        if (!cell.unit || !cell.force_country() || !countries_hostile(board, country, *cell.force_country())) continue;
        if (defs.armies.at(cell.unit->definition_index).category != ArmyCategory::fort) enemy_tiles.push_back(tile);
    }

    std::vector<ReserveUnit> pool;
    for (int tile : formation_tiles(board, country)) {
        const auto& cell = board.tiles[tile];
        if (!cell.unit) continue;
        const auto& unit = *cell.unit;
        if (unit.identity == 0) continue;
        const auto& army = defs.armies.at(unit.definition_index);
        if (army.category == ArmyCategory::fort) continue;
        const int unit_sector = resolve_unit_sector(board, tile, unit);
        if (protect_human_sector && unit_sector == board.player_sector) continue;

        // Protect a wounded fortress-holder currently pinned under immediate siege unless already designated reserve.
        const bool was_reserve = previously_assigned.contains(unit.identity);
        if (!was_reserve && std::int64_t{unit.strength} * 3 < unit.maximum_strength) continue;
        if (!was_reserve && cell.construction && cell.construction->type == 0) {
            bool close_enemy = false;
            for (int foe : enemy_tiles) {
                if (board.grid.distance(tile, foe) <= 2) {
                    close_enemy = true;
                    break;
                }
            }
            if (close_enemy && (cell.objective == 1 || cell.construction->capital_id >= 0)) continue;
        }
        const int weight = unit.strength / 4 + army.movement * 4 + (unit.commander ? 18 : 0);
        pool.push_back(ReserveUnit{tile, unit.identity, unit_sector, army.category, unit.strength, army.movement,
                                   unit.commander.has_value(), weight});
    }
    std::sort(pool.begin(), pool.end(), [](const ReserveUnit& a, const ReserveUnit& b) {
        return std::tie(b.score_weight, a.identity) < std::tie(a.score_weight, b.identity);
    });
    return pool;
}

// Joint orders are public to the two partners. They describe intent, never additional
// troops in the DBN. Use actual allied formations and route one partner sector to each call.
void collect_coalition_objectives(const CombatSnapshot& board, const CombatDefinitions& defs, int country, int round,
                                  const std::vector<std::uint8_t>& visible, ReachabilityCache& routes,
                                  const std::vector<std::vector<OwnUnitEntity>>& own,
                                  const std::vector<std::vector<EnemyUnitEntity>>& enemies,
                                  std::vector<SectorData>& sectors) {
    if (!board.city_industry || defs.ai_ablation.legacy_eval(country) || defs.ai_ablation.joint_tree_disabled(country)) return;
    const int aid = resolve_doctrine_profile(defs, board.countries.at(country), country).coalition_aid_priority;
    for (const auto& [ally, partner] : board.countries) {
        if (ally == country || !countries_allied(board, country, ally) || partner.theater_directives.empty()) continue;
        const auto relation = board.diplomacy.find(make_diplomatic_key(country, ally));
        const int trust = relation == board.diplomacy.end() ? 0 : std::clamp(relation->second.trust, -100, 100);
        const auto allied_forces = formation_tiles(board, ally);
        for (const auto& [sector, order] : partner.theater_directives) {
            if (order.target < 0 || order.target >= board.grid.tile_count() ||
                order.reviewed_round > round || static_cast<std::int64_t>(round) - order.reviewed_round > 1) continue;
            const auto& site = board.tiles[order.target];
            const bool naval = site.terrain_id == 1;
            const bool fleet_contact = naval && !site.construction;
            if (!site.active || (fleet_contact && (!visible[order.target] || !site.unit))) continue;
            int urgency = 0;
            if (order.mission == FrontMission::advance) {
                if (fleet_contact && order.assigned_reserves.empty()) continue;
                const auto opponent = visible[order.target] && site.unit ? site.force_country() : site.country;
                if (!opponent || !countries_hostile(board, country, *opponent) || !countries_hostile(board, ally, *opponent)) continue;
                int mass = 0, corps = 0;
                bool reserve_present = false;
                // At sea an escort's duel creates no territorial foothold. A reported fleet
                // concentration must still be able to intercept before the contact moves.
                const auto committed = [&] {
                    return fleet_contact ? (corps >= 2 && reserve_present && mass >= 160)
                                         : (mass >= 160 || (reserve_present && mass >= 40));
                };
                for (int tile : allied_forces) {
                    if (board.grid.distance(tile, order.target) > 7 || !is_tile_directly_visible(board, visible, tile)) continue;
                    const auto& cell = board.tiles[tile];
                    if (!cell.unit || cell.force_country() != ally) continue;
                    const auto& unit = *cell.unit;
                    if (tile != order.target && panic_blocks_support(unit, country)) continue;
                    const auto category = defs.armies.at(unit.definition_index).category;
                    if (category == ArmyCategory::fort || unit.transported || (category == ArmyCategory::navy) != naval) continue;
                    const bool assigned = unit.identity && std::find(order.assigned_reserves.begin(),
                        order.assigned_reserves.end(), unit.identity) != order.assigned_reserves.end();
                    if ((!assigned && resolve_unit_sector(board, tile, unit) != sector) ||
                        routes.route(tile, order.target).turns > (fleet_contact ? 1 : 3)) continue;
                    corps = std::min(2, corps + 1);
                    mass = std::min(200, mass + std::clamp(unit.strength, 0, 200));
                    reserve_present = reserve_present || assigned;
                    if (committed()) break;
                }
                if (!committed()) continue;
                urgency = (fleet_contact ? 14 : 28) + std::min(12, mass / 15);
            } else if (order.mission == FrontMission::defend) {
                if (site.country != ally || !site.construction || site.construction->type == 4 ||
                    (site.construction->capital_id < 0 && !site.objective && site.construction->level < 3)) continue;
                int threat = 0;
                for (const auto& front : enemies) for (const auto& enemy : front) {
                    const int distance = board.grid.distance(enemy.tile, order.target);
                    if (!enemy.directly_visible || !visible[enemy.tile] || distance > 3 || enemy.category == ArmyCategory::fort) continue;
                    const auto foe = board.tiles[enemy.tile].force_country();
                    if (foe && countries_hostile(board, ally, *foe)) {
                        if (routes.route_threat(enemy.tile, order.target).turns >= 99) continue;
                        threat = std::max(threat, std::clamp(enemy.strength, 0, 1000) / std::max(1, distance));
                    }
                }
                const int guard = visible[order.target] && site.unit ? std::clamp(site.unit->strength, 0, 1000) : 0;
                if (threat < std::max(20, guard / 2)) continue;
                urgency = 60 + std::min(35, threat / 3);
            } else continue;

            int best_sector = -1, best_eta = 4, nearest = 99;
            const OwnUnitEntity* responder = nullptr;
            for (const auto& sec : sectors) {
                if (sec.summary.player_owned) continue;
                for (const auto& unit : own[static_cast<std::size_t>(sec.summary.sector)]) {
                    const int distance = board.grid.distance(unit.tile, order.target);
                    if (unit.category == ArmyCategory::fort || (unit.category == ArmyCategory::navy) != naval ||
                        unit.transported || distance > 8) continue;
                    const auto& formation = board.tiles[unit.tile].unit;
                    if (unit.tile != order.target && formation && panic_blocks_support(*formation, country)) continue;
                    const int eta = routes.route(unit.tile, order.target).turns;
                    if (eta <= (fleet_contact ? 1 : 3) && std::tie(eta, distance) < std::tie(best_eta, nearest)) {
                        best_eta = eta;
                        nearest = distance;
                        best_sector = sec.summary.sector;
                        responder = &unit;
                    }
                }
            }
            if (!responder) continue;
            const int value = urgency * std::clamp(aid, 0, 200) * (100 + trust / 2) / (10000 + 2000 * (best_eta - 1));
            auto& goal = sectors[static_cast<std::size_t>(best_sector)].coalition;
            if (value > goal.value) {
                goal = {order.target, order.mission, value, responder->identity, std::clamp(responder->strength, 0, 200), naval};
            }
        }
    }
}


const char* reserve_departure_error(const CombatUnitSnapshot& unit, int country) {
    if (unit.behavior < 0 || unit.behavior > 2) return "stationary_garrison_off_tile_reserve";
    // Use current morale after the country refresh. Spent movement alone
    // does not invalidate a multi-turn assignment.
    if (panic_blocks_support(unit, country)) return "panicked_off_tile_reserve";
    return nullptr;
}

const char* reserve_assignment_error(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                     int source, int target) {
    const auto& unit = board.tiles[source].unit;
    const auto& policy = defs.ai_ablation.operator_trial;
    if (policy.coord_reserve_eligibility(country) && (!unit || !unit_can_execute_directive(board, defs, *unit, target)))
        return "reserve_cannot_execute_directive";
    if (policy.coord_stationary_reserve_guard(country)) {
        if (!unit || target < 0) return "stationary_garrison_off_tile_reserve";
        if (source != target) return reserve_departure_error(*unit, country);
    }
    return nullptr;
}

void validate_candidate_feasibility(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                    const std::vector<std::uint8_t>& visible,
                                    const std::map<std::uint64_t, ReserveUnit>& by_id,
                                    ReachabilityCache& reach_cache, const JointSearchConfig& config,
                                    JointCandidate& cand) {
    const auto& nation = board.countries.at(country);
    const bool protect_human = !nation.ai_controlled && board.player_sector >= 0;
    std::set<std::uint64_t> used_reserves;
    std::int64_t money = 0, industry = 0, food = 0;
    for (const auto& dir : cand.directives) {
        if (protect_human && dir.sector == board.player_sector && !dir.assigned_reserves.empty()) {
            cand.feasible = false;
            cand.infeasibility_reason = "player_sector_reserve_violation";
            return;
        }
        if (dir.budget_floor.money < 0 || dir.budget_floor.industry < 0 || dir.budget_floor.food < 0) {
            cand.feasible = false;
            cand.infeasibility_reason = "negative_budget_floor";
            return;
        }
        money += dir.budget_floor.money;
        industry += dir.budget_floor.industry;
        food += dir.budget_floor.food;
        for (const auto id : dir.assigned_reserves) {
            if (!used_reserves.insert(id).second) {
                cand.feasible = false;
                cand.infeasibility_reason = "duplicate_reserve_identity";
                return;
            }
            const auto found = by_id.find(id);
            if (found == by_id.end()) {
                cand.feasible = false;
                cand.infeasibility_reason = "missing_or_ineligible_reserve";
                return;
            }
            if (protect_human && found->second.home_sector == board.player_sector) {
                cand.feasible = false;
                cand.infeasibility_reason = "player_unit_usurpation";
                return;
            }
            if (const auto* reason = reserve_assignment_error(board, defs, country, found->second.tile, dir.target)) {
                cand.feasible = false;
                cand.infeasibility_reason = reason;
                return;
            }
            if (dir.target >= 0 && !reach_cache.can_send_reserve(found->second.tile, dir.target)) {
                cand.feasible = false;
                cand.infeasibility_reason = "unreachable_reserve";
                return;
            }
        }
        if (dir.mission == FrontMission::advance && dir.target < 0) {
            cand.feasible = false;
            cand.infeasibility_reason = "missing_advance_target";
            return;
        }
        if (defs.ai_ablation.operator_trial.coord_stale_objective_ownership_guard(country)) {
            const auto stale = validate_directive_objective_ownership(board, country, visible, dir.mission, dir.target);
            if (stale == StaleObjectiveOwnershipStatus::stale_foreign_defend_city) {
                cand.feasible = false;
                cand.infeasibility_reason = "stale_foreign_defend_target";
                return;
            }
            if (stale == StaleObjectiveOwnershipStatus::completed_friendly_advance_city) {
                cand.feasible = false;
                cand.infeasibility_reason = "completed_friendly_advance_target";
                return;
            }
        }
        if (!defs.ai_ablation.legacy_eval(country) && dir.mission == FrontMission::advance &&
            (dir.target >= board.grid.tile_count() ||
             (is_target_known_non_hostile(board, country, visible, dir.target) &&
              static_cast<std::int64_t>(dir.reviewed_round) - dir.committed_round >= 2))) {
            cand.feasible = false;
            cand.infeasibility_reason = "non_hostile_advance_target";
            return;
        }
        (void)config;
    }
    if (money > nation.resources.money || industry > nation.resources.industry ||
        food > std::max(0, nation.resources.food)) {
        cand.feasible = false;
        cand.infeasibility_reason = "budget_floor_exceeds_national_holdings";
    }
}

void ReserveBackfill::claim(int sector, int target, std::vector<std::uint64_t>& units,
                            std::set<std::uint64_t>& committed, std::size_t total_limit) const {
    for (const auto& extra : extras) {
        if (committed.size() >= total_limit) break;
        if (extra.sector == sector && extra.target == target && committed.insert(extra.id).second)
            units.push_back(extra.id);
    }
}

void ReserveBackfill::claim(JointCandidate& plan, std::set<std::uint64_t>& committed, std::size_t total_limit) const {
    if (extras.empty()) return;
    for (auto& d : plan.directives)
        claim(d.sector, d.target, d.assigned_reserves, committed, total_limit);
}

std::vector<std::uint64_t> pick_reachable_reserves(const CombatSnapshot& board, const std::vector<ReserveUnit>& pool,
                                                   ReachabilityCache& reach_cache, int target_tile, int sector,
                                                   std::size_t limit, std::set<std::uint64_t>& already_committed,
                                                   const CombatDefinitions* defs, int country, ReserveBackfill* deferred) {
    std::vector<std::uint64_t> picked;
    if (target_tile < 0 || limit == 0) return picked;
    // Pre-order candidates by primary keys (local, score_weight, distance, identity) and cap pathfinding probes
    // on large maps. This is a bounded sample, not an exact ranking of the entire pool.
    std::vector<const ReserveUnit*> candidates;
    candidates.reserve(pool.size());
    for (const auto& r : pool) {
        if (already_committed.contains(r.identity)) continue;
        if (defs && country >= 0 && reserve_assignment_error(board, *defs, country, r.tile, target_tile)) continue;
        candidates.push_back(&r);
    }
    std::sort(candidates.begin(), candidates.end(), [&](const ReserveUnit* a, const ReserveUnit* b) {
        const int a_local = a->home_sector == sector ? 1 : 0;
        const int b_local = b->home_sector == sector ? 1 : 0;
        const int da = board.grid.distance(a->tile, target_tile);
        const int db = board.grid.distance(b->tile, target_tile);
        return std::tie(b_local, b->score_weight, da, a->identity) <
               std::tie(a_local, a->score_weight, db, b->identity);
    });
    std::vector<std::pair<const ReserveUnit*, int>> ranked;
    const std::size_t effective_limit = std::min<std::size_t>(limit, 6);
    const std::size_t max_probes = std::max<std::size_t>(effective_limit * 2, 10);
    std::size_t probed = 0;
    for (const ReserveUnit* r : candidates) {
        if (ranked.size() >= effective_limit) {
            const auto* cutoff = ranked[effective_limit - 1].first;
            const int r_local = r->home_sector == sector ? 1 : 0;
            const int c_local = cutoff->home_sector == sector ? 1 : 0;
            if (r_local < c_local || (r_local == c_local && r->score_weight < cutoff->score_weight) ||
                probed >= max_probes) {
                break;
            }
        }
        if (probed >= max_probes * 2) break;
        ++probed;
        const int eta = reach_cache.reserve_arrival_turns(r->tile, target_tile);
        if (eta < 99) {
            ranked.emplace_back(r, eta);
        }
    }
    const auto original_size = ranked.size();
    // Keep the original prefix and tie handling, including pools returning more
    // than six units. Only backfill an underfilled, exhausted search. Never
    // refund in-range failures, including those served from cache.
    if (probed == max_probes * 2 && probed < candidates.size() && ranked.size() < effective_limit &&
        deferred && defs && country >= 0 && defs->ai_ablation.operator_trial.reserve_probes(country) &&
        !defs->ai_ablation.legacy_eval(country)) {
        std::size_t remaining = 0;
        for (std::size_t i = 0; i < probed; ++i)
            remaining += reach_cache.beyond_march_radius(candidates[i]->tile, target_tile);
        for (std::size_t i = probed; i < candidates.size() && remaining && ranked.size() < effective_limit; ++i) {
            const auto* r = candidates[i];
            if (reach_cache.beyond_march_radius(r->tile, target_tile)) continue;
            --remaining;
            const auto& unit = *board.tiles[r->tile].unit;
            if (!unit_can_execute_directive(board, *defs, unit, target_tile) ||
                !unit_can_take_reserve_assignment(unit, r->tile, target_tile, country)) continue;
            const int eta = reach_cache.reserve_arrival_turns(r->tile, target_tile);
            if (eta < 99) ranked.emplace_back(r, eta);
        }
    }
    const auto better = [&](const auto& pa, const auto& pb) {
        const ReserveUnit* a = pa.first;
        const ReserveUnit* b = pb.first;
        const int a_local = a->home_sector == sector ? 1 : 0;
        const int b_local = b->home_sector == sector ? 1 : 0;
        const int da = board.grid.distance(a->tile, target_tile);
        const int db = board.grid.distance(b->tile, target_tile);
        return std::tie(b_local, b->score_weight, pa.second, da, a->identity) <
               std::tie(a_local, a->score_weight, pb.second, db, b->identity);
    };
    // The first unit can become the front order's reserve. Do not reorder
    // earlier selections while filling a vacant slot.
    const auto split = ranked.begin() + static_cast<std::ptrdiff_t>(original_size);
    std::sort(ranked.begin(), split, better);
    if (split != ranked.end()) std::sort(split, ranked.end(), better);
    for (auto it = ranked.begin(); it != ranked.end(); ++it) {
        const auto* r = it->first;
        if (deferred && it >= split) {
            deferred->extras.push_back({sector, target_tile, r->identity});
            continue;
        }
        picked.push_back(r->identity);
        already_committed.insert(r->identity);
        if (picked.size() >= limit) break;
    }
    return picked;
}

std::map<int, ResourceAmounts> isolated_hub_costs(const CombatSnapshot& board, int country) {
    std::map<int, ResourceAmounts> result;
    const auto& nation = board.countries.at(country);
    if (!nation.ai_controlled || !board.city_industry || !board.dynamic_battlefield ||
        board.geographic_sectors.empty()) return result;
    for (int tile : formation_tiles(board, country)) {
        const auto& cell = board.tiles.at(tile);
        if (!cell.unit || cell.unit->turns_isolated <= 0 || cell.unit->supply_cost >= 0 ||
            !cell.active || !commands_site(board, country, tile) || cell.fire > 0 || cell.industry_disrupted ||
            // Quotes are for the upcoming action period. begin_country_turn
            // resets used on owned sites after allocation, even on capture.
            // Actual repairs still require the current period's unused site.
            !cell.construction || cell.construction->type >= 4 ||
            durability_tier(cell.construction->durability) != 0) continue;
        const int sector = site_sector(board, tile);
        const auto cost = repair_construction_cost(*cell.construction);
        const auto funds = sector_funds(board, country, sector);
        if (funds.money >= cost.money && funds.industry >= cost.industry) continue;
        // Multiple competing repairs share one local account. Request the cheapest complete quote.
        auto [it, inserted] = result.emplace(sector, cost);
        if (!inserted && cost.money < it->second.money) it->second = cost;
    }
    return result;
}

void request_hub_funding(const CombatCountrySnapshot& nation, const std::map<int, ResourceAmounts>& costs,
                         JointCandidate& candidate) {
    if (costs.empty()) return;
    // Existing balances back local spending. Future floors are requests, never a second balance.
    auto free = nation.resources;
    for (const auto& [sector, balance] : nation.sector_budgets) {
        (void)sector;
        free.money -= balance.money;
        free.industry -= balance.industry;
    }
    auto room = nation.resources;
    for (const auto& d : candidate.directives) {
        room.money -= d.budget_floor.money;
        room.industry -= d.budget_floor.industry;
        const auto it = nation.sector_budgets.find(d.sector);
        const auto balance = it == nation.sector_budgets.end() ? ResourceAmounts{} : it->second;
        // A derived candidate may inherit requests already made in its parent.
        free.money -= std::max(0, d.budget_floor.money - balance.money);
        free.industry -= std::max(0, d.budget_floor.industry - balance.industry);
    }
    for (auto& d : candidate.directives) {
        const auto repair = costs.find(d.sector);
        if (repair == costs.end()) continue;
        const auto it = nation.sector_budgets.find(d.sector);
        const auto local = it == nation.sector_budgets.end() ? ResourceAmounts{} : it->second;
        auto& floor = d.budget_floor;
        const auto& cost = repair->second;
        const int m = local.money < cost.money ? std::max(0, cost.money - floor.money) : 0;
        const int i = local.industry < cost.industry ? std::max(0, cost.industry - floor.industry) : 0;
        const int dm = std::max(0, cost.money - std::max(local.money, floor.money));
        const int di = std::max(0, cost.industry - std::max(local.industry, floor.industry));
        if (m > room.money || i > room.industry || dm > std::max(0, free.money) ||
            di > std::max(0, free.industry)) continue;
        floor.money += m;
        floor.industry += i;
        room.money -= m;
        room.industry -= i;
        free.money -= dm;
        free.industry -= di;
    }
}

ResourceAmounts capped_floor(const CombatSnapshot& board, int country, int sector, ResourceAmounts& remaining_budget,
                             int money_wish, int industry_wish) {
    const auto local = sector_funds(board, country, sector);
    ResourceAmounts floor{};
    floor.money = std::min({remaining_budget.money, local.money + remaining_budget.money / 3, money_wish});
    floor.industry =
        std::min({remaining_budget.industry, local.industry + remaining_budget.industry / 3, industry_wish});
    floor.money = std::max(0, floor.money);
    floor.industry = std::max(0, floor.industry);
    remaining_budget.money -= floor.money;
    remaining_budget.industry -= floor.industry;
    return floor;
}

} // namespace ew4::rules::theater_joint_detail

namespace ew4::rules {
std::map<int, ResourceAmounts> plan_theater_repair_floors(const CombatSnapshot& board, const CombatDefinitions& defs,
                                                        const BattleRulesContext& battle, int country) {
    if (!defs.ai_ablation.operator_trial.request_repair_funds(country) || battle.round <= 1 ||
        battle.command_centers.empty() || !board.countries.contains(country)) return {};
    const auto& nation = board.countries.at(country);
    if (nation.theater_directives.empty()) return {};
    const auto costs = theater_joint_detail::isolated_hub_costs(board, country);
    if (costs.empty()) return {};
    JointCandidate plan;
    for (const auto& [sector, d] : nation.theater_directives) {
        if (d.sector != sector) return {};
        plan.directives.push_back(d);
    }
    theater_joint_detail::request_hub_funding(nation, costs, plan);
    std::map<int, ResourceAmounts> requests;
    for (const auto& d : plan.directives) {
        if (d.budget_floor != nation.theater_directives.at(d.sector).budget_floor)
            requests.emplace(d.sector, d.budget_floor);
    }
    return requests;
}

bool unit_can_execute_directive(const CombatSnapshot& board, const CombatDefinitions& defs,
                                const CombatUnitSnapshot& unit, int target_tile) {
    if (target_tile < 0 || target_tile >= board.grid.tile_count()) return false;
    const auto& dst = board.tiles[static_cast<std::size_t>(target_tile)];
    if (!dst.active) return false;
    const auto& army = defs.armies.at(unit.definition_index);
    if (army.category == ArmyCategory::fort || army.movement <= 0) return false;
    if (dst.terrain_id == 1) {
        return army.category == ArmyCategory::navy || unit.transported;
    }
    return army.category != ArmyCategory::navy;
}

bool unit_can_take_reserve_assignment(const CombatUnitSnapshot& unit, int unit_tile, int target_tile, int country) {
    if (unit_tile < 0 || target_tile < 0) return false;
    return unit_tile == target_tile || !theater_joint_detail::reserve_departure_error(unit, country);
}
} // namespace ew4::rules

namespace ew4::rules::theater_search {
int ReachabilityCache::reserve_arrival_turns(int source, int target) {
    const auto& path = route(source, target);
    if (path.tiles.empty() || source == target) return path.turns;
    const auto& origin = board_.tiles[source];
    const int actor = *origin.force_country();
    if (!CandidateDecision::active(actor)) return path.turns;
    if (!unit_can_take_reserve_assignment(*origin.unit, source, target, actor)) return 99;
    if (path.tiles.size() != 1 || !is_tile_directly_visible(board_, visible_, target)) return path.turns;
    const auto& site = board_.tiles[target];
    if (!site.unit || !site.country || !countries_hostile(board_, actor, *site.country) ||
        target_occupied_by_hostile(actor, target) ||
        classify_observed_city_ownership(board_, actor, visible_, target) != ObservedCityOwnership::foreign)
        return path.turns;

    // The public site is hostile but its visible guest is not. The generic
    // route ends at the source. Only rule out a transfer if even a fresh march
    // and local supporting fire are both unavailable in this decision.
    const auto [entry, fresh] = can_move_or_fire_.try_emplace(source);
    if (fresh) {
        const int movement = std::max(origin.unit->movement, refreshed_movement(*origin.unit, defs_));
        const auto march = query_movement(board_, defs_, source,
                                          {actor, true, movement, visible_, MovementVisibilityMode::fog_mask_units});
        entry->second = march.capacity_reached || !march.destinations.empty() ||
                        !attack_targets(board_, defs_, source, visible_).empty();
    }
    return entry->second ? path.turns : 99;
}

bool renewable_reserve(const CombatSnapshot& board, const CombatDefinitions& defs,
                       const std::map<std::uint64_t, ReserveUnit>& by_id, ReachabilityCache& routes,
                       std::uint64_t id, int target) {
    // The current pool already excludes formations outside AI authority.
    const auto found = by_id.find(id);
    if (found == by_id.end()) return false;
    const int tile = found->second.tile;
    const auto& cell = board.tiles[tile];
    const auto& unit = cell.unit;
    return unit && unit->identity == id && unit_can_execute_directive(board, defs, *unit, target) &&
           unit_can_take_reserve_assignment(*unit, tile, target, cell.force_country().value_or(-1)) &&
           routes.can_send_reserve(tile, target);
}

std::vector<JointCandidate> deduplicate_root_candidates(std::vector<JointCandidate> proposals) {
    std::vector<JointCandidate> kept;
    kept.reserve(proposals.size());
    std::map<std::vector<theater_joint_detail::CommitmentKey>, std::size_t> root_plans;
    for (auto& plan : proposals) {
        theater_joint_detail::insert_unique_root_candidate(kept, root_plans, std::move(plan));
    }
    return kept;
}
} // namespace ew4::rules::theater_search
