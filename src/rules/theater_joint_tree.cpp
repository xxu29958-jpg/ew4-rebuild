#include "rules/theater_reachability.hpp"
#include "rules/theater_forward_model.hpp"
#include "rules/theater_ismcts.hpp"
#include "rules/theater_joint_tree.hpp"

#include "rules/ai_allegiance.hpp"
#include "rules/ai_coastal.hpp"
#include "rules/ai_front.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_influence.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/country_turn.hpp"
#include "rules/field_supply.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/movement.hpp"
#include "rules/theater_diplomacy.hpp"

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

namespace ew4::rules {
namespace {
using namespace theater_search;
// Joint coordination method basis (D022 / V3.2 §4):
// - Disjoint theater state partitioning [P01, pp.1-2]
// - Portfolio COA generation across orthogonal strategic choices [P04, pp.2-4]
// - Choice-point lookahead without modifying rule RNG [P03, pp.2-4]
// - Action-Reaction-Counteraction & scaled COFM ratios (2.5:1 / 3:1) [P13, PDF pp.38-43, 48]

using OwnUnitEntity = ScsaOwnUnit;
using EnemyUnitEntity = ScsaEnemyUnit;
using FriendlyCityEntity = ScsaFriendlyCity;
using ScoredTargetEntity = ScsaTargetSite;

int sat_add_int(int a, std::int64_t b) noexcept {
    const std::int64_t sum = static_cast<std::int64_t>(a) + b;
    return static_cast<int>(std::clamp<std::int64_t>(sum, 0, std::numeric_limits<int>::max()));
}

// Single-source root commitment signature covering ALL 10 data members of TheaterDirective
// (sector, mission, target, priority, budget_floor.{money,industry,food}, committed_round,
// reviewed_round, lead_commander_id, assigned_reserves, reserve_departures).
using CommitmentKey = std::tuple<int, FrontMission, int, int, int, int, int, int, int, int,
                                 std::vector<std::uint64_t>, std::map<std::uint64_t, int>>;

std::vector<CommitmentKey> commitment_signature(const JointCandidate& candidate) {
    std::vector<CommitmentKey> signature;
    signature.reserve(candidate.directives.size());
    for (const auto& d : candidate.directives) {
        signature.emplace_back(d.sector, d.mission, d.target, d.priority,
                               d.budget_floor.money, d.budget_floor.industry, d.budget_floor.food,
                               d.committed_round, d.reviewed_round, d.lead_commander_id,
                               d.assigned_reserves, d.reserve_departures);
    }
    std::sort(signature.begin(), signature.end());
    return signature;
}

bool insert_unique_root_candidate(std::vector<JointCandidate>& candidates,
                                  std::map<std::vector<CommitmentKey>, std::size_t>& root_plans,
                                  JointCandidate&& plan) {
    auto sig = commitment_signature(plan);
    const auto [it, inserted] = root_plans.try_emplace(std::move(sig), candidates.size());
    if (!inserted) {
        auto& existing = candidates[it->second];
        if (!existing.feasible && plan.feasible) {
            plan.id = existing.id;
            existing = std::move(plan);
            return true;
        }
        return false;
    }
    plan.id = static_cast<int>(candidates.size());
    candidates.push_back(std::move(plan));
    return true;
}

bool populate_sector_scsa_subfronts(const CombatSnapshot& board, const CombatDefinitions& defs,
                                    const BattleRulesContext& battle, int country,
                                    const std::vector<std::uint8_t>& visible, const std::vector<int>& land_comp,
                                    const std::vector<int>& sea_comp,
                                    const std::vector<OwnUnitEntity>& sec_own_units,
                                    const std::vector<FriendlyCityEntity>& sec_cities,
                                    const std::vector<EnemyUnitEntity>& sec_enemies,
                                    const std::vector<ScoredTargetEntity>& sec_targets,
                                    const std::vector<ScsaAlliedUnit>& sec_allies, ReachabilityCache& routes,
                                    SectorData& sec) {
    const ScsaSectorInput in{
        sec.summary.sector,
        sec.summary.intel_confidence,
        sec.summary.player_owned,
        sec.has_interrupted_link,
        sec.interrupted_link_tile,
        sec.national_shortage,
    };
    auto res = partition_sector_scsa_subfronts(board, defs, battle, country, visible, land_comp, in, sec_own_units,
                                               sec_cities, sec_enemies, sec_targets, sec_allies, &routes, &sea_comp);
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

int resolve_unit_sector(const CombatSnapshot& board, int tile, const CombatUnitSnapshot& unit) {
    return unit.command_sector >= 0 ? unit.command_sector : site_sector(board, tile);
}

std::map<std::uint64_t, ReserveUnit> index_reserves(const std::vector<ReserveUnit>& pool) {
    std::map<std::uint64_t, ReserveUnit> by_id;
    for (const auto& entry : pool) by_id.emplace(entry.identity, entry);
    return by_id;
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
                    if (board.grid.distance(tile, order.target) > 7) continue;
                    const auto& cell = board.tiles[tile];
                    if (!cell.unit || cell.force_country() != ally) continue;
                    const auto& unit = *cell.unit;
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

std::vector<SectorData> build_sector_summaries(const CombatSnapshot& board, const CombatDefinitions& defs,
                                               const BattleRulesContext& battle, int country,
                                               const std::vector<ReserveUnit>& reserve_pool,
                                               const std::vector<std::uint8_t>& visible,
                                               const TheaterBeliefState& belief, ReachabilityCache& routes,
                                               const std::vector<int>& land_comp) {
    const int sector_count = static_cast<int>(battle.command_centers.size());
    const auto& nation = board.countries.at(country);
    const int upkeep = country_food_consumption(board, defs, country);
    const bool shortage =
        nation.morale_pressure > 0 || nation.resources.food + country_income(board, defs, country).food < upkeep;

    std::vector<SectorData> sectors(static_cast<std::size_t>(sector_count));
    for (int s = 0; s < sector_count; ++s) {
        sectors[s].summary.sector = s;
        sectors[s].summary.local_funds = sector_funds(board, country, s);
        sectors[s].summary.player_owned =
            !nation.ai_controlled && board.player_sector == s;
        sectors[s].national_shortage = shortage;
    }

    struct EnemyForce {
        int tile = -1;
        int sector = -1;
        int strength = 0;
        std::uint64_t identity = 0;
        int movement = 2;
        ArmyCategory category = ArmyCategory::infantry;
        bool directly_observed = true;
    };
    struct AlliedForce {
        int tile = -1;
        int strength = 0;
        ArmyCategory category = ArmyCategory::infantry;
        bool transported = false;
        bool is_self = false;
    };
    struct FriendlyCity {
        int tile = -1;
        int sector = -1;
        int value = 0;
        int nearby_enemy = 0;
    };
    struct HostileTarget {
        int tile = -1;
        int sector = -1;
        int value = 0;
        int unobserved_prior = 0;
    };

    std::vector<EnemyForce> enemies;
    std::vector<AlliedForce> allies;
    std::vector<FriendlyCity> own_cities;
    std::vector<HostileTarget> hostile_targets;
    std::vector<int> player_unit_tiles;

    std::vector<std::vector<OwnUnitEntity>> sec_own_units(static_cast<std::size_t>(sector_count));
    std::vector<std::vector<EnemyUnitEntity>> sec_enemies(static_cast<std::size_t>(sector_count));
    std::vector<std::vector<ScsaAlliedUnit>> sec_allies(static_cast<std::size_t>(sector_count));
    std::vector<std::vector<FriendlyCityEntity>> sec_cities(static_cast<std::size_t>(sector_count));
    std::vector<std::vector<ScoredTargetEntity>> sec_targets(static_cast<std::size_t>(sector_count));
    std::vector<std::int64_t> observed_enemy_wide(static_cast<std::size_t>(sector_count), 0);

    // Pass 1: Collect friendly & allied forces, cities, and reconnaissance observation sources.
    for (const auto& [id, other] : board.countries) {
        const bool is_self = (id == country);
        const bool is_ally = !is_self && countries_allied(board, country, id);
        if (!is_self && !is_ally) continue;
        for (int tile : territory_and_posts(board, id)) {
            const auto& cell = board.tiles[tile];
            const int geo_sector = site_sector(board, tile);
            if (is_self) {
                if (cell.unit && cell.force_country() == id) {
                    const int s = resolve_unit_sector(board, tile, *cell.unit);
                    const auto& army = defs.armies.at(cell.unit->definition_index);
                    const auto cat = army.category;
                    if (cat != ArmyCategory::fort) {
                        allies.push_back(AlliedForce{tile, cell.unit->strength, cat, cell.unit->transported, true});
                    }
                    if (s >= 0 && s < sector_count) {
                        auto& sec = sectors[s];
                        ++sec.summary.own_units;
                        sec.summary.own_strength = sat_add_int(sec.summary.own_strength, cell.unit->strength);
                        if (cell.unit->turns_isolated > 0) ++sec.isolated_units;
                        sec_own_units[static_cast<std::size_t>(s)].push_back(OwnUnitEntity{
                            tile, s, cell.unit->identity, cell.unit->strength, cell.unit->maximum_strength, cat,
                            cell.unit->equipment, cell.unit->turns_isolated > 0, cell.unit->transported});
                        if (cat == ArmyCategory::navy || cell.unit->transported) sec.has_naval_force = true;
                        if (cat != ArmyCategory::navy && cat != ArmyCategory::fort) {
                            sec.has_land_force = true;
                            sec.land_own_strength = sat_add_int(sec.land_own_strength, cell.unit->strength);
                            if (cell.unit->strength > sec.land_lead_strength) {
                                sec.land_lead_strength = cell.unit->strength;
                                sec.land_lead_unit_id = cell.unit->identity;
                                sec.land_lead_tile = tile;
                                sec.land_lead_movement = std::max(1, army.movement);
                            }
                        } else if (cell.unit->transported) {
                            sec.land_own_strength = sat_add_int(sec.land_own_strength, cell.unit->strength);
                            if (cell.unit->strength > sec.land_lead_strength) {
                                sec.land_lead_strength = cell.unit->strength;
                                sec.land_lead_unit_id = cell.unit->identity;
                                sec.land_lead_tile = tile;
                                sec.land_lead_movement = std::max(1, army.movement);
                            }
                        }
                        if (sec.summary.player_owned) player_unit_tiles.push_back(tile);
                        if (cat != ArmyCategory::fort && cell.unit->strength > sec.lead_own_strength) {
                            sec.lead_own_strength = cell.unit->strength;
                            sec.lead_own_unit_id = cell.unit->identity;
                            sec.lead_own_tile = tile;
                            sec.lead_own_movement = std::max(1, army.movement);
                        }
                    }
                }
                if (cell.country == id && cell.construction && cell.construction->type != 4 && geo_sector >= 0 && geo_sector < sector_count) {
                    const int imp = site_importance(cell);
                    auto& sec = sectors[geo_sector];
                    if (imp > sec.defend_value) {
                        if (sec.summary.key_city >= 0 && sec.summary.key_city != tile) {
                            sec.depth_fallback_tile = sec.summary.key_city;
                        }
                        sec.defend_value = imp;
                        sec.summary.key_city = tile;
                    } else if (sec.depth_fallback_tile < 0 && tile != sec.summary.key_city) {
                        sec.depth_fallback_tile = tile;
                    }
                    own_cities.push_back(FriendlyCity{tile, geo_sector, imp, 0});
                }
            } else if (is_ally) {
                if (cell.unit && cell.force_country() == id) {
                    const auto& army = defs.armies.at(cell.unit->definition_index);
                    const auto cat = army.category;
                    if (cat != ArmyCategory::fort) {
                        allies.push_back(AlliedForce{tile, cell.unit->strength, cat, cell.unit->transported, false});
                        if (geo_sector >= 0 && geo_sector < sector_count) {
                            sectors[geo_sector].allied_sector_strength =
                                sat_add_int(sectors[geo_sector].allied_sector_strength, cell.unit->strength);
                            sec_allies[static_cast<std::size_t>(geo_sector)].push_back(
                                ScsaAlliedUnit{tile, cell.unit->strength, cat, cell.unit->transported});
                        }
                    }
                }
            }
        }
    }

    // Directly observed enemies from `visible[tile] > 0`, plus public unobserved settlements and DBN belief mass.
    for (const auto& [id, other] : board.countries) {
        if (id == country || !countries_hostile(board, country, id)) continue;
        for (int tile : territory_and_posts(board, id)) {
            const auto& cell = board.tiles[tile];
            const int geo_sector = site_sector(board, tile);
            if (!visible[tile]) {
                // Public static settlement geography may be targeted across operational depth without reading `cell.unit`;
                // unknown enemy garrison carries a non-zero epistemic prior (V3.2 L250).
                if (!defs.ai_ablation.legacy_eval(country) && cell.construction && cell.country == id &&
                    cell.construction->type != 4 && geo_sector >= 0 && geo_sector < sector_count) {
                    const int prior = epistemic_unobserved_site_threat(cell);
                    hostile_targets.push_back(HostileTarget{tile, geo_sector, site_importance(cell), prior});
                    auto& sec = sectors[geo_sector];
                    if (sec.primary_unobserved_site_tile < 0 ||
                        prior > epistemic_unobserved_site_threat(board.tiles[sec.primary_unobserved_site_tile])) {
                        sec.primary_unobserved_site_tile = tile;
                    }
                }
                continue;
            }
            if (cell.unit && cell.force_country() == id) {
                const auto& army = defs.armies.at(cell.unit->definition_index);
                const auto cat = army.category;
                enemies.push_back(EnemyForce{tile, geo_sector, cell.unit->strength, cell.unit->identity,
                                             std::max(1, army.movement), cat, true});
                if (geo_sector >= 0 && geo_sector < sector_count) {
                    auto& sec = sectors[geo_sector];
                    ++sec.summary.enemy_units;
                    ++sec.summary.observed_enemy_units;
                    sec.summary.enemy_threat = sat_add_int(sec.summary.enemy_threat, cell.unit->strength);
                    sec.observed_enemy_strength = sat_add_int(sec.observed_enemy_strength, cell.unit->strength);
                    observed_enemy_wide[static_cast<std::size_t>(geo_sector)] += std::max(0, cell.unit->strength);
                    sec_enemies[static_cast<std::size_t>(geo_sector)].push_back(EnemyUnitEntity{
                        tile, geo_sector, cell.unit->identity, cell.unit->strength, cell.unit->maximum_strength, cat,
                        true, cell.unit->transported});
                    if (cat != ArmyCategory::fort) {
                        const bool is_navy_only = cat == ArmyCategory::navy && !cell.unit->transported;
                        if (!is_navy_only) {
                            sec.land_enemy_strength = sat_add_int(sec.land_enemy_strength, cell.unit->strength);
                        }
                        if (cell.unit->identity != 0) {
                            sec.visible_enemies.push_back(SectorActor{
                                cell.unit->identity, tile, cell.unit->strength, std::max(1, army.movement),
                                is_navy_only, false, id, cat, cell.unit->transported, army.minimum_range,
                                army.maximum_range});
                        }
                        if (cell.unit->strength > sec.lead_enemy_strength) {
                            sec.lead_enemy_strength = cell.unit->strength;
                            sec.lead_enemy_unit_id = cell.unit->identity;
                            sec.lead_enemy_tile = tile;
                            sec.lead_enemy_movement = std::max(1, army.movement);
                        }
                    }
                }
            }
            if (cell.country == id && cell.construction && (cell.construction->type != 4 || shortage) && geo_sector >= 0 &&
                geo_sector < sector_count) {
                hostile_targets.push_back(HostileTarget{tile, geo_sector, site_importance(cell), 0});
            } else if (!cell.construction && cell.unit && cell.force_country() == id && geo_sector >= 0 &&
                       geo_sector < sector_count && (battle.victory_mode != 0 || cell.terrain_id == 1)) {
                hostile_targets.push_back(HostileTarget{tile, geo_sector, cell.terrain_id == 1 ? 24 : 28, 0});
            }
        }
    }

    for (const auto& vc : belief.vanished_contacts) {
        if (vc.map_sector < 0 || vc.map_sector >= sector_count || vc.map_tile < 0 || vc.present_prob_permille < 150) {
            continue;
        }
        const std::int64_t est_raw =
            (static_cast<std::int64_t>(vc.discounted_strength) * static_cast<std::int64_t>(vc.present_prob_permille)) /
            1000LL;
        const int est_str = static_cast<int>(std::clamp<std::int64_t>(est_raw, 1, std::numeric_limits<int>::max()));
        sec_enemies[static_cast<std::size_t>(vc.map_sector)].push_back(EnemyUnitEntity{
            vc.map_tile, vc.map_sector, vc.identity, est_str, std::max(est_str, vc.raw_strength),
            vc.inferred_category, false, vc.transported});
    }

    for (const auto& sb : belief.sector_beliefs) {
        if (sb.sector < 0 || sb.sector >= sector_count) continue;
        auto& sec = sectors[sb.sector];
        sec.summary.estimated_enemy_threat = sb.expected_hidden_strength;
        sec.summary.enemy_threat = sat_add_int(sec.summary.enemy_threat, sb.expected_hidden_strength);
        sec.hidden_stddev = sb.stddev_hidden_strength;
        sec.unobserved_site_strength = sb.unobserved_site_strength;
        sec.recon_uncertainty = sb.recon_uncertainty;
        sec.posture = sb.posture;
    }

    for (auto& sec : sectors) {
        if (!sec.visible_enemies.empty()) {
            std::sort(sec.visible_enemies.begin(), sec.visible_enemies.end(),
                      [](const SectorActor& a, const SectorActor& b) {
                          return std::tie(b.strength, a.id) < std::tie(a.strength, b.id);
                      });
            std::vector<SectorActor> compact;
            compact.reserve(6);
            int land_cnt = 0;
            int navy_cnt = 0;
            for (const auto& actor : sec.visible_enemies) {
                if (actor.is_navy) {
                    if (navy_cnt < 2) {
                        compact.push_back(actor);
                        ++navy_cnt;
                    }
                } else if (land_cnt < 4) {
                    compact.push_back(actor);
                    ++land_cnt;
                }
            }
            sec.visible_enemies = std::move(compact);
        }
        if (sec.summary.enemy_threat <= 0 && sec.unobserved_site_strength <= 0) {
            sec.summary.intel_confidence = 0;
        } else if (sec.summary.enemy_threat <= 0) {
            sec.summary.intel_confidence = 45;
        } else {
            const std::int64_t hidden_mass =
                static_cast<std::int64_t>(sec.summary.estimated_enemy_threat) + sec.unobserved_site_strength / 2;
            const std::int64_t total_mass = std::max<std::int64_t>(
                1, observed_enemy_wide[static_cast<std::size_t>(sec.summary.sector)] +
                       static_cast<std::int64_t>(sec.summary.estimated_enemy_threat) +
                       sec.unobserved_site_strength / 2);
            sec.summary.intel_confidence =
                static_cast<int>(std::clamp<std::int64_t>(100 - (hidden_mass * 60LL) / total_mass, 35, 100));
        }
    }

    for (const auto& cargo : board.consignments) {
        if (cargo.country != country) continue;
        const int link = interrupted_link(board, cargo, visible);
        if (link >= 0) {
            const int s = site_sector(board, link);
            if (s >= 0 && s < sector_count) {
                sectors[s].has_interrupted_link = true;
                if (sectors[s].interrupted_link_tile < 0) sectors[s].interrupted_link_tile = link;
            }
        }
    }

    // In `city_industry` theater mode, physical consignments are empty and field supply is implicit.
    // When a friendly formation is isolated (`turns_isolated > 0`), run an exact fog-safe bounded
    // land-supply counterfactual matching `field_supply.cpp` (active tiles, fire, river/bridge/terrain,
    // visible hostile screening +2, visible hostile fortification +2, and land_limit=8) so we ONLY
    // nominate a visible hostile tile whose recapture actually restores land supply to `iso_tile`.
    if (board.city_industry && !own_cities.empty()) {
        for (int s = 0; s < sector_count; ++s) {
            auto& sec = sectors[static_cast<std::size_t>(s)];
            if (sec.has_interrupted_link) continue;
            // Find highest-strength isolated own land unit in this sector.
            int iso_tile = -1;
            int iso_strength = 0;
            for (const auto& ou : sec_own_units[static_cast<std::size_t>(s)]) {
                if (ou.category == ArmyCategory::navy || ou.category == ArmyCategory::fort || ou.transported) continue;
                if (ou.isolated && ou.strength > iso_strength) {
                    iso_strength = ou.strength;
                    iso_tile = ou.tile;
                }
            }
            if (iso_tile < 0 || board.tiles[static_cast<std::size_t>(iso_tile)].terrain_id == 1) continue;

            // Collect working own (cost 0) and allied (cost 1) supply hubs within land_limit (8) hexes of `iso_tile`.
            constexpr int kLandSupplyLimit = 8;
            std::vector<std::pair<int, int>> candidate_hubs; // (tile, init_cost)
            for (const auto& city : own_cities) {
                const auto& ccell = board.tiles[static_cast<std::size_t>(city.tile)];
                if (ccell.industry_disrupted || ccell.fire > 0 || !ccell.construction || ccell.construction->type >= 4) {
                    continue;
                }
                if (board.dynamic_battlefield && ccell.construction->durability < 30) continue;
                const int d = board.grid.distance(iso_tile, city.tile);
                if (d > 0 && d <= kLandSupplyLimit) {
                    candidate_hubs.emplace_back(city.tile, 0);
                }
            }
            for (const auto& [other_c, ally] : board.countries) {
                if (other_c == country || !countries_share_supply_port(board, country, other_c)) continue;
                for (int cid : ally.territory_order) {
                    const auto& ccell = board.tiles[static_cast<std::size_t>(cid)];
                    if (ccell.terrain_id == 1 || ccell.industry_disrupted || ccell.fire > 0 ||
                        !ccell.construction || ccell.construction->type >= 4) {
                        continue;
                    }
                    if (board.dynamic_battlefield && ccell.construction->durability < 30) continue;
                    const int d = board.grid.distance(iso_tile, cid);
                    if (d > 0 && d <= kLandSupplyLimit - 1) {
                        candidate_hubs.emplace_back(cid, 1);
                    }
                }
            }
            if (candidate_hubs.empty()) continue;

            // Bounded radius-(kLandSupplyLimit+1) BFS around `iso_tile` to collect strictly visible hostile
            // screeners and visible hostile land candidate tiles (zero fog leakage).
            std::vector<int> vis_screeners;
            std::vector<int> candidates;
            {
                std::unordered_map<int, int> rdist;
                std::queue<int> rq;
                rdist[iso_tile] = 0;
                rq.push(iso_tile);
                while (!rq.empty()) {
                    const int cur = rq.front();
                    rq.pop();
                    const int d = rdist[cur];
                    if (cur != iso_tile && static_cast<std::size_t>(cur) < visible.size() &&
                        visible[static_cast<std::size_t>(cur)] > 0) {
                        const auto& cell = board.tiles[static_cast<std::size_t>(cur)];
                        if (cell.active && cell.terrain_id != 1) {
                            const bool hostile_land =
                                cell.country && countries_hostile(board, country, *cell.country);
                            const bool vis_hostile_unit =
                                cell.unit && cell.force_country() &&
                                countries_hostile(board, country, *cell.force_country());
                            if (vis_hostile_unit && cell.unit->morale != -3 && cell.unit->fort_cooldown == 0 &&
                                !cell.unit->transported) {
                                const auto& army = defs.armies.at(cell.unit->definition_index);
                                if (army.minimum_range <= 1 && army.maximum_range >= 1) {
                                    vis_screeners.push_back(cur);
                                }
                            }
                            if (d <= kLandSupplyLimit && cell.fire == 0 && (hostile_land || vis_hostile_unit)) {
                                candidates.push_back(cur);
                            }
                        }
                    }
                    if (d >= kLandSupplyLimit + 1) continue;
                    for (int nb : board.grid.neighbors(cur)) {
                        if (nb < 0 || nb >= board.grid.tile_count() || rdist.contains(nb)) continue;
                        rdist[nb] = d + 1;
                        rq.push(nb);
                    }
                }
            }
            if (candidates.empty()) continue;

            // Exact fog-safe land-supply reachability counterfactual matching `field_supply.cpp`:
            // returns restored supply_cost (<= kLandSupplyLimit) if recapturing `clear_tile` restores supply, else -1.
            auto restored_supply_cost = [&](int clear_tile) -> int {
                std::unordered_set<int> screened;
                for (int su : vis_screeners) {
                    if (su == clear_tile) continue;
                    for (int nb : board.grid.neighbors(su)) {
                        if (nb >= 0 && nb < board.grid.tile_count() &&
                            board.tiles[static_cast<std::size_t>(nb)].terrain_id != 1) {
                            screened.insert(nb);
                        }
                    }
                }
                std::unordered_map<int, int> cost_map;
                std::array<std::vector<int>, kLandSupplyLimit + 1> layers;
                for (const auto& [hub, icost] : candidate_hubs) {
                    if (auto it = cost_map.find(hub); it == cost_map.end() || icost < it->second) {
                        cost_map[hub] = icost;
                        layers[static_cast<std::size_t>(icost)].push_back(hub);
                    }
                }
                for (int cost = 0; cost < kLandSupplyLimit; ++cost) {
                    for (int cur : layers[static_cast<std::size_t>(cost)]) {
                        if (cost_map[cur] != cost) continue;
                        if (cur == iso_tile) return cost;
                        const auto nbrs = board.grid.neighbors(cur);
                        for (int edge = 0; edge < 6; ++edge) {
                            const int nxt = nbrs[static_cast<std::size_t>(edge)];
                            if (nxt < 0 || nxt >= board.grid.tile_count()) continue;
                            const auto& ncell = board.tiles[static_cast<std::size_t>(nxt)];
                            if (!ncell.active || ncell.terrain_id == 1 || ncell.fire > 0) continue;
                            if (nxt != clear_tile && ncell.country &&
                                !countries_can_pass(board, country, *ncell.country)) {
                                continue;
                            }
                            const int crossing = board.tiles[static_cast<std::size_t>(cur)].river_edges & (1u << edge);
                            const auto& bridges = board.tiles[static_cast<std::size_t>(cur)].bridge_edges;
                            const bool bridged = (bridges[0] | bridges[1] | bridges[2]) & (1u << edge);
                            const bool vis_nxt = static_cast<std::size_t>(nxt) < visible.size() &&
                                                 visible[static_cast<std::size_t>(nxt)] > 0;
                            const bool hostile_fort =
                                nxt != clear_tile && vis_nxt && board.dynamic_battlefield &&
                                is_trench_or_bunker(ncell.installation) && ncell.installation_durability >= 30 &&
                                ncell.country && countries_hostile(board, country, *ncell.country);
                            const int next_cost = cost + 1 + ((crossing && !bridged) ? 1 : 0) +
                                                  ((ncell.terrain_id >= 2 && ncell.terrain_id <= 6) ? 1 : 0) +
                                                  (screened.contains(nxt) ? 2 : 0) + (hostile_fort ? 2 : 0);
                            if (next_cost > kLandSupplyLimit) continue;
                            auto it = cost_map.find(nxt);
                            if (it == cost_map.end() || next_cost < it->second) {
                                cost_map[nxt] = next_cost;
                                if (nxt == iso_tile) return next_cost;
                                layers[static_cast<std::size_t>(next_cost)].push_back(nxt);
                            }
                        }
                    }
                }
                const auto it = cost_map.find(iso_tile);
                return (it != cost_map.end() && it->second <= kLandSupplyLimit) ? it->second : -1;
            };

            // Only nominate a visible hostile tile if clearing nothing fails AND clearing that exact tile restores supply!
            if (restored_supply_cost(-1) < 0) {
                int best_cut = -1;
                std::tuple<int, int, int> best_key{999, 999, 999999};
                for (int cand : candidates) {
                    const int rcost = restored_supply_cost(cand);
                    if (rcost < 0) continue;
                    const auto key = std::make_tuple(board.grid.distance(iso_tile, cand), rcost, cand);
                    if (key < best_key) {
                        best_key = key;
                        best_cut = cand;
                    }
                }
                if (best_cut >= 0) {
                    sec.has_interrupted_link = true;
                    sec.interrupted_link_tile = best_cut;
                }
            }
        }
    }

    const std::vector<int> sea_comp = compute_sea_components(board);

    // Track genuine local enemy pressure around friendly cities (matching local distance<=3
    // and weighing allied coalition units nearby so strongly screened allies stay on offense).
    for (auto& city : own_cities) {
        auto& city_sec = sectors[city.sector];
        if (city.tile != city_sec.summary.key_city) {
            city_sec.depth_fallback_value += std::min(40, city.value / 2);
        }
        const bool city_dry = board.tiles[static_cast<std::size_t>(city.tile)].terrain_id != 1;
        const int city_comp = city_dry ? land_comp[static_cast<std::size_t>(city.tile)] : -1;
        std::int64_t threat_wide = 0;
        int foes_within_3 = 0;
        int foes_adjacent = 0;
        for (const auto& foe : enemies) {
            if (foe.category == ArmyCategory::fort) continue;
            const int d = board.grid.distance(foe.tile, city.tile);
            if (d <= 3) {
                const auto& fcell = board.tiles[static_cast<std::size_t>(foe.tile)];
                const bool foe_transported = fcell.unit && fcell.unit->transported;
                const bool foe_dry = fcell.terrain_id != 1 && foe.category != ArmyCategory::navy && !foe_transported;
                const int foe_comp = foe_dry ? land_comp[static_cast<std::size_t>(foe.tile)] : -1;
                const bool foe_same_land = city_dry && foe_dry && city_comp >= 0 && foe_comp == city_comp;
                if (foe.category == ArmyCategory::navy && city_dry) {
                    const int foe_min_r =
                        fcell.unit ? defs.armies.at(fcell.unit->definition_index).minimum_range : 1;
                    const int foe_max_r =
                        fcell.unit ? defs.armies.at(fcell.unit->definition_index).maximum_range : 1;
                    const int foe_sea = (foe.tile >= 0 && foe.tile < board.grid.tile_count())
                                            ? sea_comp[static_cast<std::size_t>(foe.tile)]
                                            : -1;
                    if (!sea_component_within_range(board, sea_comp, city.tile, foe_sea, foe_min_r, foe_max_r)) {
                        continue;
                    }
                } else if (((foe_dry && !foe_same_land) || foe_transported)) {
                    const int foe_max_r =
                        fcell.unit ? defs.armies.at(fcell.unit->definition_index).maximum_range : 1;
                    if (foe_dry && city_dry && foe_comp >= 0 && city_comp >= 0 && foe_comp != city_comp &&
                        foe_max_r <= 1) {
                        continue;
                    }
                    if (routes.route_threat(foe.tile, city.tile).turns >= 99) {
                        continue;
                    }
                }
                ++foes_within_3;
                if (d <= 1) ++foes_adjacent;
                threat_wide += std::max(0, foe.strength) / std::max(1, d);
            } else if (city.tile == city_sec.summary.key_city && foe.directly_observed &&
                       foe.sector == city.sector && foe.category != ArmyCategory::navy && d <= foe.movement + 1) {
                // A two-turn concentration can require relief before the old three-hex alarm sounds.
                const int eta = routes.route_attack(foe.tile, city.tile).turns;
                if (eta <= 2) {
                    const std::int64_t app_add =
                        (static_cast<std::int64_t>(std::max(0, foe.strength)) * (eta == 1 ? 100LL : 75LL)) / 100LL;
                    city_sec.approaching_strength = sat_add_int(city_sec.approaching_strength, app_add);
                }
            }
        }
        const auto& tile_cell = board.tiles[city.tile];
        const bool is_prior_target = [&]() {
            const auto prev = nation.theater_directives.find(city.sector);
            return prev != nation.theater_directives.end() && prev->second.target == city.tile &&
                   (prev->second.mission == FrontMission::advance || prev->second.mission == FrontMission::defend);
        }();
        const bool strategic_city =
            (tile_cell.construction && tile_cell.construction->capital_id >= 0) ||
            tile_cell.objective == 1 || own_cities.size() == 1 || is_prior_target;
        const bool needs_relief_check =
            strategic_city && city.tile == city_sec.summary.key_city && city_sec.approaching_strength > 0;
        const bool needs_ally_check = strategic_city && (foes_within_3 > 0 || needs_relief_check);

        auto ally_can_support_city = [&](int tile, ArmyCategory cat, bool transported) -> bool {
            if (tile == city.tile) return true;
            if (city_dry && city_comp >= 0 && !transported && cat != ArmyCategory::navy) {
                if (tile >= 0 && tile < board.grid.tile_count() &&
                    board.tiles[static_cast<std::size_t>(tile)].terrain_id != 1) {
                    const int ac = land_comp[static_cast<std::size_t>(tile)];
                    if (ac >= 0) return ac == city_comp;
                }
            }
            return routes.route(tile, city.tile).turns < 99;
        };
        std::int64_t allied_local_wide = 0;
        if (needs_ally_check) {
            for (const auto& ally : allies) {
                if (board.grid.distance(ally.tile, city.tile) <= 5 &&
                    ally_can_support_city(ally.tile, ally.category, ally.transported)) {
                    allied_local_wide += std::max(0, ally.strength);
                }
            }
        }
        std::int64_t connected_sector_allies = 0;
        if (needs_relief_check && static_cast<std::int64_t>(city_sec.approaching_strength) > allied_local_wide) {
            for (const auto& al : sec_allies[static_cast<std::size_t>(city.sector)]) {
                if (ally_can_support_city(al.tile, al.category, al.transported)) {
                    connected_sector_allies += std::max(0, al.strength);
                }
            }
        }
        const int allied_local_strength =
            static_cast<int>(std::clamp<std::int64_t>(allied_local_wide, 0, std::numeric_limits<int>::max()));
        const bool city_garrisoned = tile_cell.unit.has_value();
        const bool relief_due =
            needs_relief_check &&
            static_cast<std::int64_t>(city_sec.approaching_strength) >
                allied_local_wide + connected_sector_allies / 2;
        if (relief_due) threat_wide = std::max<std::int64_t>(threat_wide, city_sec.approaching_strength);
        const bool ratio_threatened =
            strategic_city &&
            (relief_due || (foes_within_3 > 0 &&
                            ((foes_adjacent > 0 && !city_garrisoned) ||
                             threat_wide * 2 >= std::max<std::int64_t>(1, allied_local_wide))));
        const int threat =
            static_cast<int>(std::clamp<std::int64_t>(threat_wide, 0, std::numeric_limits<int>::max()));
        city.nearby_enemy = ratio_threatened ? threat : 0;
        sec_cities[static_cast<std::size_t>(city.sector)].push_back(
            FriendlyCityEntity{city.tile, city.sector, city.value, city.nearby_enemy, ratio_threatened});
        if (ratio_threatened) {
            auto& sec = sectors[city.sector];
            sec.max_city_threat = std::max(sec.max_city_threat, threat);
            const int weighted = city.value + std::min(120, threat / 2);
            if (sec.best_defend_city < 0 || weighted > sec.defend_value) {
                sec.defend_value = weighted;
                sec.best_defend_city = city.tile;
                sec.allied_nearby_strength = allied_local_strength;
            }
        }
    }

    const auto own_formations = formation_tiles(board, country);
    collect_coalition_objectives(board, defs, country, battle.round, visible, routes, sec_own_units, sec_enemies, sectors);

    // Precompute which navigable seas each dry landmass component borders, so coastal amphibious
    // staging never credits landlocked or disconnected-lake units.
    int max_land_comp = -1;
    for (int c : land_comp) {
        if (c > max_land_comp) max_land_comp = c;
    }
    std::vector<std::vector<int>> land_comp_seas(static_cast<std::size_t>(std::max(0, max_land_comp + 1)));
    for (int t = 0; t < board.grid.tile_count(); ++t) {
        const int lc = land_comp[static_cast<std::size_t>(t)];
        if (lc < 0) continue;
        const auto nbrs = board.grid.neighbors(t);
        auto& seas = land_comp_seas[static_cast<std::size_t>(lc)];
        for (int dir = 0; dir < 6; ++dir) {
            const int nb = nbrs[static_cast<std::size_t>(dir)];
            if (nb < 0) continue;
            const int sc = sea_comp[static_cast<std::size_t>(nb)];
            if (sc < 0) continue;
            const int opp = (dir + 3) % 6;
            if ((board.tiles[static_cast<std::size_t>(nb)].sea_blocked_edges & (1u << opp)) != 0) continue;
            if (std::find(seas.begin(), seas.end(), sc) == seas.end()) seas.push_back(sc);
        }
    }
    std::vector<std::vector<int>> sector_navy_seas(static_cast<std::size_t>(sector_count));
    for (int s = 0; s < sector_count; ++s) {
        auto& nseas = sector_navy_seas[static_cast<std::size_t>(s)];
        for (const auto& ou : sec_own_units[static_cast<std::size_t>(s)]) {
            if (ou.category != ArmyCategory::navy && !ou.transported) continue;
            const int sc = (ou.tile >= 0 && ou.tile < board.grid.tile_count())
                               ? sea_comp[static_cast<std::size_t>(ou.tile)]
                               : -1;
            if (sc >= 0 && std::find(nseas.begin(), nseas.end(), sc) == nseas.end()) {
                nseas.push_back(sc);
            }
        }
    }
    const bool has_embark_card = defs.cards.contains(46);
    auto has_common_sea = [](const std::vector<int>& a, const std::vector<int>& b) noexcept -> bool {
        for (int sa : a) {
            if (std::find(b.begin(), b.end(), sa) != b.end()) return true;
        }
        return false;
    };
    auto tile_adjacent_to_tgt_sea = [&](int tile, const std::vector<int>& tgt_seas) noexcept -> bool {
        const auto nbrs = board.grid.neighbors(tile);
        for (int dir = 0; dir < 6; ++dir) {
            const int nb = nbrs[static_cast<std::size_t>(dir)];
            if (nb < 0) continue;
            const int sc = sea_comp[static_cast<std::size_t>(nb)];
            if (sc < 0) continue;
            const int opp = (dir + 3) % 6;
            if ((board.tiles[static_cast<std::size_t>(nb)].sea_blocked_edges & (1u << opp)) != 0) continue;
            if (std::find(tgt_seas.begin(), tgt_seas.end(), sc) != tgt_seas.end()) return true;
        }
        return false;
    };

    for (auto& sec : sectors) {
        const int s = sec.summary.sector;
        if (sec.summary.player_owned) {
            int closest_enemy = 99;
            for (int pt : player_unit_tiles) {
                for (const auto& foe : enemies) {
                    closest_enemy = std::min(closest_enemy, board.grid.distance(pt, foe.tile));
                }
            }
            if (closest_enemy <= 6) {
                sec.summary.player_advance_pressure = (7 - closest_enemy) * 12;
            }
        }
        int best_target_score = std::numeric_limits<int>::min();
        for (const auto& tgt : hostile_targets) {
            const auto& tcell = board.tiles[tgt.tile];
            const bool tgt_visible = visible[tgt.tile] > 0;
            const bool tgt_known_unit = tgt_visible && tcell.unit.has_value();
            const bool is_sea_target = tcell.terrain_id == 1;
            if (is_sea_target && !sec.has_naval_force) continue;
            std::vector<int> tgt_seas;
            if (!is_sea_target) {
                for (int nb : board.grid.neighbors(tgt.tile)) {
                    if (nb >= 0 && board.tiles[nb].active && board.tiles[nb].terrain_id == 1) {
                        const int sc = sea_comp[static_cast<std::size_t>(nb)];
                        if (sc >= 0 && std::find(tgt_seas.begin(), tgt_seas.end(), sc) == tgt_seas.end()) {
                            tgt_seas.push_back(sc);
                        }
                    }
                }
            }
            const bool tgt_coastal = !tgt_seas.empty();
            const bool sec_has_tgt_navy =
                sec.has_naval_force && !tgt_seas.empty() &&
                has_common_sea(sector_navy_seas[static_cast<std::size_t>(s)], tgt_seas);
            if (!is_sea_target && !sec.has_land_force && !(sec_has_tgt_navy && tgt_coastal && tgt_known_unit)) {
                continue;
            }
            int min_d = 40;
            for (int tile : own_formations) {
                const auto& u = board.tiles[tile].unit;
                if (!u || resolve_unit_sector(board, tile, *u) != s) continue;
                const auto cat = defs.armies.at(u->definition_index).category;
                if (cat == ArmyCategory::fort) continue;
                bool can_engage = false;
                if (is_sea_target) {
                    can_engage = (cat == ArmyCategory::navy || u->transported);
                } else if (cat == ArmyCategory::navy) {
                    can_engage = !sec.has_land_force && sec_has_tgt_navy && tgt_coastal && tgt_known_unit;
                } else {
                    const bool same_landmass =
                        board.tiles[tile].terrain_id != 1 && land_comp[tile] >= 0 &&
                        land_comp[tile] == land_comp[tgt.tile];
                    bool amphib_coastal = false;
                    if (tgt_coastal && !same_landmass && board.tiles[tile].terrain_id != 1 &&
                        (cat == ArmyCategory::infantry || cat == ArmyCategory::cavalry) &&
                        (nation.transport_technology > 0 || (sec_has_tgt_navy && has_embark_card)) &&
                        board.grid.distance(tile, tgt.tile) <= 18) {
                        const int lc = land_comp[static_cast<std::size_t>(tile)];
                        if (sec_has_tgt_navy) {
                            amphib_coastal =
                                lc >= 0 && has_common_sea(land_comp_seas[static_cast<std::size_t>(lc)], tgt_seas);
                        } else {
                            amphib_coastal = tile_adjacent_to_tgt_sea(tile, tgt_seas);
                        }
                    }
                    can_engage = u->transported || same_landmass || amphib_coastal;
                }
                if (can_engage) min_d = std::min(min_d, board.grid.distance(tile, tgt.tile));
            }
            if (min_d == 40) continue;
            if (tgt.sector != s && board.grid.distance(tgt.tile, battle.command_centers[s]) > 18 && min_d > 10) continue;
            int local_allies = 0;
            const int tgt_comp = !is_sea_target ? land_comp[static_cast<std::size_t>(tgt.tile)] : -1;
            std::vector<const AlliedForce*> deferred_allies;
            for (const auto& ally : allies) {
                if (board.grid.distance(ally.tile, tgt.tile) > 6) continue;
                const bool ally_dry = !ally.transported && ally.category != ArmyCategory::navy &&
                                      board.tiles[static_cast<std::size_t>(ally.tile)].terrain_id != 1;
                const int ally_comp = ally_dry ? land_comp[static_cast<std::size_t>(ally.tile)] : -1;
                if (ally_dry && !is_sea_target && ally_comp >= 0 && tgt_comp >= 0 && ally_comp == tgt_comp) {
                    if (++local_allies >= 6) break;
                } else {
                    deferred_allies.push_back(&ally);
                }
            }
            if (local_allies < 6) {
                for (const AlliedForce* ally_ptr : deferred_allies) {
                    const auto& ally = *ally_ptr;
                    const bool ally_dry = !ally.transported && ally.category != ArmyCategory::navy &&
                                          board.tiles[static_cast<std::size_t>(ally.tile)].terrain_id != 1;
                    const int ally_comp = ally_dry ? land_comp[static_cast<std::size_t>(ally.tile)] : -1;
                    const auto& acell = board.tiles[static_cast<std::size_t>(ally.tile)];
                    const int ally_max_r =
                        acell.unit ? defs.armies.at(acell.unit->definition_index).maximum_range : 1;
                    const bool cross_island_impossible =
                        ally_dry && !is_sea_target && ally_comp >= 0 && tgt_comp >= 0 && ally_comp != tgt_comp &&
                        (!tgt_known_unit || ally_max_r <= 1);
                    bool can_support = false;
                    if (!cross_island_impossible && routes.route_threat(ally.tile, tgt.tile).turns < 99) {
                        can_support = true;
                    } else if (ally.is_self && ally_dry && !is_sea_target && tgt_coastal &&
                               (ally.category == ArmyCategory::infantry || ally.category == ArmyCategory::cavalry) &&
                               (nation.transport_technology > 0 || (sec_has_tgt_navy && has_embark_card))) {
                        if (sec_has_tgt_navy) {
                            can_support =
                                ally_comp >= 0 &&
                                has_common_sea(land_comp_seas[static_cast<std::size_t>(ally_comp)], tgt_seas);
                        } else {
                            can_support = tile_adjacent_to_tgt_sea(ally.tile, tgt_seas);
                        }
                    }
                    if (can_support && ++local_allies >= 6) break;
                }
            }
            int local_foes = 0;
            for (const auto& foe : enemies) {
                if (board.grid.distance(foe.tile, tgt.tile) > 3) continue;
                const auto& fcell = board.tiles[static_cast<std::size_t>(foe.tile)];
                const bool foe_transported = fcell.unit && fcell.unit->transported;
                const bool foe_dry = fcell.terrain_id != 1 && foe.category != ArmyCategory::navy && !foe_transported;
                const int foe_comp = foe_dry ? land_comp[static_cast<std::size_t>(foe.tile)] : -1;
                const bool foe_same_land = !is_sea_target && foe_dry && tgt_comp >= 0 && foe_comp == tgt_comp;
                if (foe.category == ArmyCategory::navy && !is_sea_target) {
                    const int foe_min_r =
                        fcell.unit ? defs.armies.at(fcell.unit->definition_index).minimum_range : 1;
                    const int foe_max_r =
                        fcell.unit ? defs.armies.at(fcell.unit->definition_index).maximum_range : 1;
                    const int foe_sea = (foe.tile >= 0 && foe.tile < board.grid.tile_count())
                                            ? sea_comp[static_cast<std::size_t>(foe.tile)]
                                            : -1;
                    if (!sea_component_within_range(board, sea_comp, tgt.tile, foe_sea, foe_min_r, foe_max_r)) {
                        continue;
                    }
                } else if (((foe_dry && !foe_same_land) || foe_transported)) {
                    const int foe_max_r =
                        fcell.unit ? defs.armies.at(fcell.unit->definition_index).maximum_range : 1;
                    if (foe_dry && !is_sea_target && foe_comp >= 0 && tgt_comp >= 0 && foe_comp != tgt_comp &&
                        (!tgt_known_unit || foe_max_r <= 1)) {
                        continue;
                    }
                    if (routes.route_threat(foe.tile, tgt.tile).turns >= 99) {
                        continue;
                    }
                }
                if (++local_foes >= 6) break;
            }
            int score = 12 * std::min(local_allies, 6) - 5 * std::min(min_d, 40) - 7 * std::min(local_foes, 6);
            if (sec.coalition.target == tgt.tile && sec.coalition.mission == FrontMission::advance) score += sec.coalition.value;
            if (tgt.unobserved_prior > 0) {
                score -= std::min(28, tgt.unobserved_prior / 5);
            }
            if (tcell.construction) {
                score += 4 * tcell.construction->level;
                if (tcell.construction->capital_id >= 0) score += 36;
            } else if (tgt_known_unit && min_d <= 12) {
                score += 42;
            }
            if (tcell.objective == 1) score += 75;
            if (is_sea_target && min_d <= 2 && tgt_known_unit) {
                score += (min_d <= 1 ? 50 : 28);
            }
            // Approach-aware culminating-point stall decay (CALL 20-06 [P13]; Liddell Hart Indirect Approach):
            // decay choked close-contact axes (`stall_threshold = 4` at `min_d <= 3`) while allowing long-range
            // maritime/continental expeditions (`min_d > 5` or actively shrinking approach distance) to complete transit.
            if (!defs.ai_ablation.stall_rot_disabled(country) && !defs.ai_ablation.legacy_eval(country)) {
                if (const auto prev = nation.theater_directives.find(s);
                    prev != nation.theater_directives.end() && prev->second.mission == FrontMission::advance &&
                    prev->second.target == tgt.tile) {
                    const int elapsed = battle.round - prev->second.committed_round;
                    const bool actively_closing =
                        (nation.front.sector == s && nation.front.target == tgt.tile && nation.front.stalled == 0 &&
                         battle.round > nation.front.issued_round);
                    const int stall_threshold = std::clamp(3 + min_d / 2, 4, 9);
                    if (!actively_closing && elapsed >= stall_threshold) {
                        score -= 14 * std::min(12, elapsed - stall_threshold + 1);
                    } else if (elapsed >= 0 && elapsed < stall_threshold) {
                        // Active target commitment hysteresis: sustain momentum on the chosen axis until
                        // capture or culminating stall rather than thrashing between distant sub-fronts.
                        score += 18;
                    }
                }
            }
            sec.scored_targets.emplace_back(score, tgt.tile);
            sec_targets[static_cast<std::size_t>(s)].push_back(
                ScoredTargetEntity{tgt.tile, tgt.value, score, tgt.unobserved_prior, min_d});
            if (score > best_target_score) {
                best_target_score = score;
                sec.best_attack_target = tgt.tile;
                sec.attack_value = tgt.value;
                sec.best_target_distance = min_d;
                sec.target_unobserved_prior = tgt.unobserved_prior;
            }
        }

        if (sec.summary.own_units > 0) {
            sec.summary.supply_health = std::max(10, 100 - (sec.isolated_units * 80) / sec.summary.own_units);
        }

        // Minimum reserve arrival turns toward this sector's primary focus tile.
        const int anchor = sec.best_defend_city >= 0 ? sec.best_defend_city : sec.best_attack_target;
        if (anchor >= 0) {
            int min_turns = 99;
            for (const auto& res : reserve_pool) {
                const int move = std::max(1, res.movement);
                const int d = board.grid.distance(res.tile, anchor);
                const int t = (d + move - 1) / move;
                min_turns = std::min(min_turns, t);
            }
            sec.summary.min_arrival_turns = min_turns;
        }

        const bool endangered =
            sec.best_defend_city >= 0 && sec.max_city_threat > 0 &&
            (static_cast<std::int64_t>(sec.max_city_threat) * 2 >=
                 std::max<std::int64_t>(1, static_cast<std::int64_t>(sec.summary.own_strength) + sec.allied_nearby_strength / 3) ||
             (board.tiles[sec.best_defend_city].construction &&
              (board.tiles[sec.best_defend_city].construction->capital_id >= 0 ||
               board.tiles[sec.best_defend_city].objective == 1) &&
              static_cast<std::int64_t>(sec.max_city_threat) * 3 >= std::max<std::int64_t>(1, sec.summary.own_strength)));

        if (sec.has_interrupted_link && sec.summary.own_units > 0) {
            sec.summary.suggested_mission = FrontMission::restore_supply;
            sec.summary.target_tile = sec.interrupted_link_tile;
        } else if (endangered || (sec.summary.own_units == 0 && sec.best_defend_city >= 0)) {
            sec.summary.suggested_mission = FrontMission::defend;
            sec.summary.target_tile = sec.best_defend_city;
        } else if (sec.coalition.target >= 0 && sec.coalition.mission == FrontMission::defend) {
            sec.summary.suggested_mission = FrontMission::defend;
            sec.summary.target_tile = sec.coalition.target;
        } else if (shortage && sec.best_attack_target < 0 && sec.best_defend_city >= 0) {
            sec.summary.suggested_mission = FrontMission::regroup;
            sec.summary.target_tile = sec.best_defend_city;
        } else if (sec.best_attack_target >= 0) {
            sec.summary.suggested_mission = FrontMission::advance;
            sec.summary.target_tile = sec.best_attack_target;
        } else {
            sec.summary.suggested_mission = FrontMission::defend;
            sec.summary.target_tile = sec.summary.key_city >= 0 ? sec.summary.key_city : -1;
        }

        int urgency = 0;
        if (sec.summary.own_units > 0 || sec.summary.enemy_units > 0 || sec.summary.key_city >= 0) {
            urgency += static_cast<int>(std::clamp<std::int64_t>(static_cast<std::int64_t>(sec.summary.enemy_threat) / 8, 0, 90));
            if (endangered) urgency += 65 + sec.defend_value / 2;
            if (sec.summary.suggested_mission == FrontMission::advance) urgency += sec.attack_value / 2;
            if (sec.has_interrupted_link) urgency += 35;
            if (sec.summary.own_units > sec.summary.enemy_units) urgency += 15;
            urgency += sec.summary.player_advance_pressure;
        }
        sec.summary.urgency = urgency + (sec.coalition.target == sec.summary.target_tile ? sec.coalition.value / 2 : 0);
    }

    // Keep only sectors where the nation actually holds forces, sites, supply links, or player authority.
    std::vector<SectorData> active;
    for (auto& sec : sectors) {
        if (sec.summary.own_units > 0 || sec.summary.key_city >= 0 || sec.has_interrupted_link ||
            sec.summary.player_owned) {
            const auto si = static_cast<std::size_t>(sec.summary.sector);
            const bool filtered_disconnected =
                populate_sector_scsa_subfronts(board, defs, battle, country, visible, land_comp, sea_comp,
                                               sec_own_units[si], sec_cities[si], sec_enemies[si], sec_targets[si],
                                               sec_allies[si], routes, sec);
            int connected_allied = 0;
            for (int k = 0; k < std::clamp(sec.summary.subfront_count, 1, 2); ++k) {
                connected_allied =
                    sat_add_int(connected_allied, sec.summary.subfronts[static_cast<std::size_t>(k)].allied_strength);
            }
            sec.allied_sector_strength = connected_allied;
            if (sec.summary.subfront_count == 1 && !filtered_disconnected) {
                sec.summary.subfronts[0].enemy_strength =
                    std::max(sec.summary.subfronts[0].enemy_strength, sec.summary.enemy_threat);
            }
            sec.commander = evaluate_sector_commander_synergy(board, defs, country, sec.summary.sector);
            if (!defs.ai_ablation.lanchester_uncalibrated(country) && !defs.ai_ablation.legacy_eval(country) &&
                !sec.summary.player_owned && sec.summary.own_units > 0 && sec.summary.suggested_mission == FrontMission::advance) {
                const auto& psf = sec.summary.subfronts[static_cast<std::size_t>(
                    std::clamp(sec.summary.primary_subfront, 0, std::clamp(sec.summary.subfront_count, 1, 2) - 1))];
                const int other_foe =
                    sec.summary.subfront_count == 2
                        ? sec.summary.subfronts[static_cast<std::size_t>(1 - sec.summary.primary_subfront)].enemy_strength
                        : 0;
                const auto fv_urg = build_subfront_combat_features(psf, FrontMission::advance, 0, 0, 1, false,
                                                                   sec.isolated_units, sec.summary.subfront_count,
                                                                   other_foe, sec.target_unobserved_prior);
                const auto pred_urg = default_calibrated_combat_model().predict_all(fv_urg);
                // SCSA breakthrough priority: favor high-capture, low-attrition open axes over choked forts.
                const int scsa_urg_adj = static_cast<int>(std::lround(
                    (static_cast<double>(pred_urg.p_siege_capture) - 0.25) * 44.0 -
                    static_cast<double>(pred_urg.friendly_attrition_mean) * 18.0));
                sec.summary.urgency = std::max(0, sec.summary.urgency + scsa_urg_adj);
            }
            active.push_back(std::move(sec));
        }
    }
    return active;
}

void validate_candidate_feasibility(const CombatSnapshot& board, const CombatDefinitions& defs, int country,
                                    const std::vector<std::uint8_t>& visible,
                                    const std::map<std::uint64_t, ReserveUnit>& by_id,
                                    ReachabilityCache& reach_cache, const JointSearchConfig& config,
                                    JointCandidate& cand) {
    const auto& nation = board.countries.at(country);
    const bool protect_human = !nation.ai_controlled && board.player_sector >= 0;
    std::set<std::uint64_t> used_reserves;
    ResourceAmounts floor_sum{};
    for (const auto& dir : cand.directives) {
        if (protect_human && dir.sector == board.player_sector && !dir.assigned_reserves.empty()) {
            cand.feasible = false;
            cand.infeasibility_reason = "player_sector_reserve_violation";
            return;
        }
        if (dir.budget_floor.money < 0 || dir.budget_floor.industry < 0) {
            cand.feasible = false;
            cand.infeasibility_reason = "negative_budget_floor";
            return;
        }
        floor_sum.money += dir.budget_floor.money;
        floor_sum.industry += dir.budget_floor.industry;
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
            if (dir.target >= 0 &&
                !reach_cache.can_reach(found->second.tile, dir.target, board.tiles[found->second.tile].unit->definition_index)) {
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
    if (floor_sum.money > nation.resources.money || floor_sum.industry > nation.resources.industry) {
        cand.feasible = false;
        cand.infeasibility_reason = "budget_floor_exceeds_national_holdings";
    }
}

std::vector<std::uint64_t> pick_reachable_reserves(const CombatSnapshot& board, const std::vector<ReserveUnit>& pool,
                                                   ReachabilityCache& reach_cache, int target_tile, int sector,
                                                   std::size_t limit, std::set<std::uint64_t>& already_committed) {
    std::vector<std::uint64_t> picked;
    if (target_tile < 0 || limit == 0) return picked;
    // Pre-order candidates by primary keys (local, score_weight, distance, identity) and cap pathfinding probes
    // so large 1000-unit maps never expand 60+ unreachable distant reserves while preserving exact top-K selection.
    std::vector<const ReserveUnit*> candidates;
    candidates.reserve(pool.size());
    for (const auto& r : pool) {
        if (already_committed.contains(r.identity)) continue;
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
        const int eta = reach_cache.arrival_turns(r->tile, target_tile, board.tiles[r->tile].unit->definition_index);
        if (eta < 99) {
            ranked.emplace_back(r, eta);
        }
    }
    std::sort(ranked.begin(), ranked.end(), [&](const auto& pa, const auto& pb) {
        const ReserveUnit* a = pa.first;
        const ReserveUnit* b = pb.first;
        const int a_local = a->home_sector == sector ? 1 : 0;
        const int b_local = b->home_sector == sector ? 1 : 0;
        const int da = board.grid.distance(a->tile, target_tile);
        const int db = board.grid.distance(b->tile, target_tile);
        return std::tie(b_local, b->score_weight, pa.second, da, a->identity) <
               std::tie(a_local, a->score_weight, pb.second, db, b->identity);
    });
    for (const auto& [r, eta] : ranked) {
        (void)eta;
        picked.push_back(r->identity);
        already_committed.insert(r->identity);
        if (picked.size() >= limit) break;
    }
    return picked;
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

} // namespace

namespace theater_search {
std::vector<JointCandidate> deduplicate_root_candidates(std::vector<JointCandidate> proposals) {
    std::vector<JointCandidate> kept;
    kept.reserve(proposals.size());
    std::map<std::vector<CommitmentKey>, std::size_t> root_plans;
    for (auto& plan : proposals) {
        insert_unique_root_candidate(kept, root_plans, std::move(plan));
    }
    return kept;
}
} // namespace theater_search

const JointCandidate* JointDecisionTrace::chosen() const {
    for (const auto& c : candidates) {
        if (c.id == chosen_candidate_id) return &c;
    }
    return nullptr;
}

JointDecisionTrace evaluate_theater_joint_tree(const CombatSnapshot& board, const CombatDefinitions& defs,
                                               const BattleRulesContext& battle, int country,
                                               const JointSearchConfig& config) {
    JointDecisionTrace trace;
    trace.country = country;
    trace.round = battle.round;
    if (battle.command_centers.empty() || !board.countries.contains(country)) {
        trace.fell_back_to_local = true;
        trace.fallback_reason = "no_command_centers";
        return trace;
    }
    if (defs.ai_ablation.joint_tree_disabled(country)) {
        const auto visible = compute_theater_visibility(board, defs, country);
        const auto belief = build_theater_belief_state(board, defs, battle, country, visible);
        trace.contacts = belief.updated_contacts;
        trace.sector_posture_priors = belief.updated_sector_posture_priors;
        trace.info_set_hash = belief.info_set_hash;
        const auto reserve_pool =
            collect_reserve_pool(board, defs, country, visible, board.countries.at(country).theater_directives);
        ReachabilityCache routes(board, defs, visible, config.reserve_reach_turns);
        const auto land_comp = compute_dry_land_components(board);
        auto sector_data =
            build_sector_summaries(board, defs, battle, country, reserve_pool, visible, belief, routes, land_comp);
        for (const auto& s : sector_data) trace.summaries.push_back(s.summary);
        trace.fell_back_to_local = true;
        trace.fallback_reason = "ablate_joint_tree";
        return trace;
    }

    const auto& nation = board.countries.at(country);
    const auto visible = compute_theater_visibility(board, defs, country);
    const auto belief = build_theater_belief_state(board, defs, battle, country, visible);
    trace.contacts = belief.updated_contacts;
    trace.sector_posture_priors = belief.updated_sector_posture_priors;
    trace.info_set_hash = belief.info_set_hash;
    const auto reserve_pool = collect_reserve_pool(board, defs, country, visible, nation.theater_directives);
    const auto by_id = index_reserves(reserve_pool);
    ReachabilityCache reach_cache(board, defs, visible, config.reserve_reach_turns);
    const auto land_comp = std::make_shared<const std::vector<int>>(compute_dry_land_components(board));
    auto sector_data =
        build_sector_summaries(board, defs, battle, country, reserve_pool, visible, belief, reach_cache, *land_comp);
    for (const auto& s : sector_data) trace.summaries.push_back(s.summary);

    // Filter actionable non-player sectors sorted by urgency descending.
    std::vector<SectorData> ai_sectors;
    for (const auto& s : sector_data) {
        if (!s.summary.player_owned) ai_sectors.push_back(s);
    }
    std::sort(ai_sectors.begin(), ai_sectors.end(), [](const SectorData& a, const SectorData& b) {
        return std::tie(b.summary.urgency, a.summary.sector) < std::tie(a.summary.urgency, b.summary.sector);
    });
    if (ai_sectors.empty()) {
        trace.fell_back_to_local = true;
        trace.fallback_reason = "no_active_ai_theater";
        return trace;
    }

    if (config.max_node_budget <= 1) {
        trace.nodes_evaluated = 0;
        trace.fell_back_to_local = true;
        trace.fallback_reason = "node_budget_exhausted";
        return trace;
    }

    const auto& primary = ai_sectors[0];
    const auto* secondary = ai_sectors.size() > 1 ? &ai_sectors[1] : nullptr;

    auto make_directive = [&](const SectorData& s, FrontMission mission, int target, int prio,
                              ResourceAmounts budget, std::vector<std::uint64_t> reserves) {
        TheaterDirective d;
        d.sector = s.summary.sector;
        d.lead_commander_id = s.commander.lead_commander_id;
        d.mission = mission;
        d.target = target;
        d.priority = prio;
        d.budget_floor = budget;
        d.reviewed_round = battle.round;
        d.committed_round = battle.round;
        if (const auto prev = nation.theater_directives.find(d.sector); prev != nation.theater_directives.end()) {
            if (prev->second.mission == d.mission && prev->second.target == d.target &&
                (defs.ai_ablation.legacy_eval(country) ? (prev->second.assigned_reserves == reserves) : true)) {
                d.committed_round = prev->second.committed_round;
            }
        }
        d.assigned_reserves = std::move(reserves);
        return d;
    };

    auto fallback_hold = [](const SectorData& sec) -> std::pair<FrontMission, int> {
        if (sec.best_defend_city >= 0) return {FrontMission::defend, sec.best_defend_city};
        if (sec.summary.key_city >= 0) return {FrontMission::defend, sec.summary.key_city};
        if (sec.summary.target_tile < 0 && sec.summary.suggested_mission == FrontMission::advance) {
            return {FrontMission::defend, -1};
        }
        return {sec.summary.suggested_mission, sec.summary.target_tile};
    };

    // Hierarchical Portfolio Search [P04]: unthreatened tertiary/colonial theaters (i >= 2) whose organic forces
    // were NOT stripped into primary/secondary reserves retain autonomous offensive initiative.
    auto local_initiative_or_hold = [&fallback_hold, &by_id](
                                        const SectorData& sec,
                                        const std::set<std::uint64_t>& committed_ids) -> std::pair<FrontMission, int> {
        if (sec.best_defend_city >= 0 || sec.has_interrupted_link) {
            return fallback_hold(sec);
        }
        std::int64_t stripped = 0;
        for (const auto rid : committed_ids) {
            const auto it = by_id.find(rid);
            if (it != by_id.end() && it->second.home_sector == sec.summary.sector) {
                stripped += std::max(0, it->second.strength);
            }
        }
        const std::int64_t rem_own = std::max<std::int64_t>(0, static_cast<std::int64_t>(sec.summary.own_strength) - stripped);
        const std::int64_t eff_local = rem_own + sec.allied_sector_strength / 2;
        const std::int64_t foe = sec.summary.enemy_threat;
        const bool offshore_naval = !sec.has_land_force && sec.has_naval_force && rem_own > 0 && sec.best_attack_target >= 0;
        if (sec.best_attack_target >= 0 &&
            (offshore_naval || (eff_local >= 75 && eff_local * 4 >= std::max<std::int64_t>(1, foe) * 5))) {
            return {FrontMission::advance, sec.best_attack_target};
        }
        return fallback_hold(sec);
    };

    std::vector<JointCandidate> candidates;
    std::map<std::vector<CommitmentKey>, std::size_t> root_plans;
    const bool distinct_search = board.city_industry && !defs.ai_ablation.ismcts_disabled(country) &&
                                 !defs.ai_ablation.legacy_eval(country) && !defs.ai_ablation.ply1_only(country);
    auto add_candidate = [&](JointCandidate&& plan) {
        validate_candidate_feasibility(board, defs, country, visible, by_id, reach_cache, config, plan);
        if (distinct_search) {
            return insert_unique_root_candidate(candidates, root_plans, std::move(plan));
        }
        plan.id = static_cast<int>(candidates.size());
        candidates.push_back(std::move(plan));
        return true;
    };
    // COA 0: Concentrate primary urgent theater (multiple reserves if available) while holding secondary.
    {
        JointCandidate c;
        c.id = 0;
        c.label = "concentrate_primary_defend_secondary";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        const std::size_t primary_cap = std::max<std::size_t>(2, reserve_pool.size());
        auto res0 = pick_reachable_reserves(board, reserve_pool, reach_cache, primary.summary.target_tile,
                                            primary.summary.sector, primary_cap, committed);
        const int money_wish = std::max(0, std::min(120, avail.money / 2));
        const int ind_wish = std::max(0, std::min(40, avail.industry / 2));
        c.directives.push_back(make_directive(
            primary, primary.summary.suggested_mission, primary.summary.target_tile, 100,
            capped_floor(board, country, primary.summary.sector, avail, money_wish, ind_wish), std::move(res0)));
        for (std::size_t i = 1; i < ai_sectors.size(); ++i) {
            const auto& sec = ai_sectors[i];
            const auto [miss, tgt] = i == 1 ? fallback_hold(sec) : local_initiative_or_hold(sec, committed);
            c.directives.push_back(make_directive(sec, miss, tgt, std::max(10, 60 - 15 * static_cast<int>(i)),
                                                  capped_floor(board, country, sec.summary.sector, avail, 40, 15), {}));
        }
        add_candidate(std::move(c));
    }

    // COA 1: Multi-theater parallel allocation (distribute distinct reserves across top-2 theaters;
    // in a controlled single-reserve scenario, allocate the reserve to secondary to prove opportunity cost).
    if (secondary && static_cast<int>(candidates.size()) < config.max_candidates) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "multi_theater_split_reserves";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        std::vector<std::uint64_t> res0;
        std::vector<std::uint64_t> res1;
        if (reserve_pool.size() >= 2) {
            const std::size_t share0 = (reserve_pool.size() + 1) / 2;
            res0 = pick_reachable_reserves(board, reserve_pool, reach_cache, primary.summary.target_tile,
                                           primary.summary.sector, share0, committed);
            res1 = pick_reachable_reserves(board, reserve_pool, reach_cache, secondary->summary.target_tile,
                                           secondary->summary.sector, reserve_pool.size() - res0.size(), committed);
        } else if (reserve_pool.size() == 1) {
            res1 = pick_reachable_reserves(board, reserve_pool, reach_cache, secondary->summary.target_tile,
                                           secondary->summary.sector, 1, committed);
        }
        const bool secondary_got_sole_reserve = res0.empty() && !res1.empty();
        const bool bias_leads_secondary =
            !defs.ai_ablation.legacy_eval(country) && secondary->summary.sector == nation.strategic_bias_sector &&
            primary.best_defend_city < 0 && primary.summary.suggested_mission == FrontMission::advance &&
            secondary->summary.suggested_mission == FrontMission::advance &&
            (primary.summary.urgency - secondary->summary.urgency <= 15);
        const int pri_prio = secondary_got_sole_reserve ? 80 : (bias_leads_secondary ? 84 : 88);
        const int sec_prio = secondary_got_sole_reserve
                                 ? 85
                                 : (bias_leads_secondary
                                        ? 90
                                        : ((secondary->summary.suggested_mission == FrontMission::defend &&
                                            secondary->summary.enemy_threat == 0)
                                               ? 60
                                               : 82));
        c.directives.push_back(make_directive(
            primary, res0.empty() && primary.best_defend_city >= 0 ? FrontMission::defend : primary.summary.suggested_mission,
            res0.empty() && primary.best_defend_city >= 0 ? primary.best_defend_city : primary.summary.target_tile, pri_prio,
            capped_floor(board, country, primary.summary.sector, avail, 80, 25), std::move(res0)));
        c.directives.push_back(make_directive(
            *secondary, secondary->summary.suggested_mission, secondary->summary.target_tile, sec_prio,
            capped_floor(board, country, secondary->summary.sector, avail, 80, 25), std::move(res1)));
        for (std::size_t i = 2; i < ai_sectors.size(); ++i) {
            const auto [miss, tgt] = local_initiative_or_hold(ai_sectors[i], committed);
            c.directives.push_back(make_directive(ai_sectors[i], miss, tgt, 35, ResourceAmounts{}, {}));
        }
        add_candidate(std::move(c));
    }

    // COA 2: Flank diversion / push attacking theater nearest strategic reward while holding primary defendable city.
    if (secondary && (secondary->best_attack_target >= 0 || secondary->summary.enemy_threat > 0) &&
        static_cast<int>(candidates.size()) < config.max_candidates) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "flank_diversion_hold_primary";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        const auto sec_tgt = secondary->best_attack_target >= 0 ? secondary->best_attack_target : secondary->summary.target_tile;
        auto res1 = pick_reachable_reserves(board, reserve_pool, reach_cache, sec_tgt, secondary->summary.sector,
                                            std::max<std::size_t>(1, reserve_pool.size()), committed);
        const auto [pri_miss, pri_tgt] = fallback_hold(primary);
        c.directives.push_back(make_directive(primary, pri_miss, pri_tgt, 65,
                                              capped_floor(board, country, primary.summary.sector, avail, 50, 20), {}));
        c.directives.push_back(make_directive(
            *secondary, secondary->best_attack_target >= 0 ? FrontMission::advance : secondary->summary.suggested_mission,
            sec_tgt, 95, capped_floor(board, country, secondary->summary.sector, avail, 100, 35), std::move(res1)));
        for (std::size_t i = 2; i < ai_sectors.size(); ++i) {
            const auto [miss, tgt] = local_initiative_or_hold(ai_sectors[i], committed);
            c.directives.push_back(make_directive(ai_sectors[i], miss, tgt, 30, ResourceAmounts{}, {}));
        }
        add_candidate(std::move(c));
    }

    // COA 3: Supply & rear consolidation (protect capitals, preserve treasury, keep offshore naval engagements).
    if (static_cast<int>(candidates.size()) < config.max_candidates) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "consolidate_supply_and_rear";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        for (std::size_t i = 0; i < ai_sectors.size(); ++i) {
            const auto& sec = ai_sectors[i];
            const auto [hold_miss, hold_tgt] = fallback_hold(sec);
            const bool offshore_naval =
                !sec.has_land_force && sec.has_naval_force && sec.best_defend_city < 0 && sec.summary.key_city < 0 &&
                sec.best_attack_target >= 0;
            const auto miss = sec.has_interrupted_link
                                  ? FrontMission::restore_supply
                                  : ((sec.best_defend_city >= 0 || sec.summary.key_city >= 0)
                                         ? FrontMission::defend
                                         : (offshore_naval ? FrontMission::advance : FrontMission::regroup));
            const int tgt = sec.has_interrupted_link ? sec.interrupted_link_tile : (offshore_naval ? sec.best_attack_target : hold_tgt);
            (void)hold_miss;
            auto res = (sec.best_defend_city >= 0 || sec.has_interrupted_link || offshore_naval ||
                        (miss == FrontMission::defend && sec.summary.enemy_threat > 0 && tgt >= 0))
                           ? pick_reachable_reserves(board, reserve_pool, reach_cache, tgt, sec.summary.sector, 1,
                                                     committed)
                           : std::vector<std::uint64_t>{};
            c.directives.push_back(make_directive(
                sec, miss, tgt, std::max(10, 85 - 20 * static_cast<int>(i)),
                capped_floor(board, country, sec.summary.sector, avail, 30, 10), std::move(res)));
        }
        add_candidate(std::move(c));
    }

    // COA 4: Operational reserve retention across multi-theater states (commit up to N-1 reserves, keeping 1 for Ply 3 counteraction).
    if (secondary && reserve_pool.size() >= 2 && static_cast<int>(candidates.size()) < config.max_candidates) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "balanced_keep_operational_reserve";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        const std::size_t total_commit = reserve_pool.size() - 1;
        const std::size_t pri_limit = secondary && total_commit >= 2 ? (total_commit + 1) / 2 : total_commit;
        auto res0 = pick_reachable_reserves(board, reserve_pool, reach_cache, primary.summary.target_tile,
                                            primary.summary.sector, pri_limit, committed);
        c.directives.push_back(make_directive(
            primary, primary.summary.suggested_mission, primary.summary.target_tile, 85,
            capped_floor(board, country, primary.summary.sector, avail, 80, 25), std::move(res0)));
        if (secondary) {
            const std::size_t sec_limit = total_commit > committed.size() ? total_commit - committed.size() : 0;
            auto res1 =
                sec_limit > 0
                    ? pick_reachable_reserves(board, reserve_pool, reach_cache, secondary->summary.target_tile,
                                              secondary->summary.sector, sec_limit, committed)
                    : std::vector<std::uint64_t>{};
            const auto [miss, tgt] = fallback_hold(*secondary);
            const bool can_push = secondary->best_attack_target >= 0 && !res1.empty();
            const auto sec_miss = can_push ? FrontMission::advance
                                           : (miss == FrontMission::advance && tgt < 0 ? FrontMission::defend : miss);
            const int sec_tgt = can_push ? secondary->best_attack_target : tgt;
            c.directives.push_back(make_directive(
                *secondary, sec_miss, sec_tgt, 75,
                capped_floor(board, country, secondary->summary.sector, avail, 60, 20), std::move(res1)));
        }
        for (std::size_t i = secondary ? 2 : 1; i < ai_sectors.size(); ++i) {
            const auto& sec = ai_sectors[i];
            const auto [miss, tgt] = i >= 2 ? local_initiative_or_hold(sec, committed) : fallback_hold(sec);
            c.directives.push_back(make_directive(sec, miss, tgt, std::max(20, 65 - 12 * static_cast<int>(i)),
                                                  capped_floor(board, country, sec.summary.sector, avail, 40, 15), {}));
        }
        add_candidate(std::move(c));
    }

    // COA 5: Preserve still-live existing directives if prior plan exists; replace completed (`!hostile`) targets
    // cleanly while retaining operational reserve allocations rather than dropping reserves to empty.
    if (!nation.theater_directives.empty() && static_cast<int>(candidates.size()) < config.max_candidates) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "maintain_prior_commitments";
        std::set<std::uint64_t> committed;
        std::vector<bool> stale_refresh(ai_sectors.size(), false);
        for (std::size_t i = 0; i < ai_sectors.size(); ++i) {
            const auto& sec = ai_sectors[i];
            if (const auto prev = nation.theater_directives.find(sec.summary.sector);
                prev != nation.theater_directives.end()) {
                const bool stale_completed_advance =
                    !defs.ai_ablation.legacy_eval(country) && prev->second.mission == FrontMission::advance &&
                    (prev->second.target < 0 || prev->second.target >= board.grid.tile_count() ||
                     (is_target_known_non_hostile(board, country, visible, prev->second.target) &&
                      battle.round - prev->second.committed_round >= 2));
                stale_refresh[i] = stale_completed_advance;
                if (!stale_completed_advance) {
                    committed.insert(prev->second.assigned_reserves.begin(), prev->second.assigned_reserves.end());
                }
            }
        }
        for (std::size_t i = 0; i < ai_sectors.size(); ++i) {
            const auto& sec = ai_sectors[i];
            if (const auto prev = nation.theater_directives.find(sec.summary.sector);
                prev != nation.theater_directives.end()) {
                if (!stale_refresh[i]) {
                    auto copy = prev->second;
                    copy.reviewed_round = battle.round;
                    c.directives.push_back(std::move(copy));
                } else {
                    const int tgt = sec.best_defend_city >= 0 ? sec.best_defend_city : sec.summary.target_tile;
                    const bool needs_reserves =
                        sec.summary.suggested_mission == FrontMission::advance || sec.best_defend_city >= 0 ||
                        sec.has_interrupted_link || sec.summary.enemy_threat > 0;
                    const std::size_t desired = std::max<std::size_t>(1, prev->second.assigned_reserves.size());
                    auto refreshed_res =
                        needs_reserves
                            ? pick_reachable_reserves(board, reserve_pool, reach_cache, tgt, sec.summary.sector,
                                                      desired, committed)
                            : std::vector<std::uint64_t>{};
                    c.directives.push_back(
                        make_directive(sec, sec.summary.suggested_mission, tgt, prev->second.priority,
                                       prev->second.budget_floor, std::move(refreshed_res)));
                }
            } else {
                const int tgt = sec.best_defend_city >= 0 ? sec.best_defend_city : sec.summary.target_tile;
                c.directives.push_back(make_directive(sec, sec.summary.suggested_mission, tgt, 35, ResourceAmounts{}, {}));
            }
        }
        add_candidate(std::move(c));
    }

    // Vary a concrete objective while retaining other theaters' commitments.
    // The portfolio changes with observed sites and units and their reachable corridors.
    for (const auto& sector : ai_sectors) {
        if (static_cast<int>(candidates.size()) >= config.max_candidates || candidates.empty()) break;
        auto ranked = sector.scored_targets;
        std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (const auto& [score, tile] : ranked) {
            (void)score;
            if (tile == sector.summary.target_tile) continue;
            auto variation = candidates.front();
            auto selected = std::find_if(variation.directives.begin(), variation.directives.end(),
                [&](const auto& d) { return d.sector == sector.summary.sector; });
            if (selected == variation.directives.end()) break;
            std::set<std::uint64_t> used;
            for (const auto& other : variation.directives)
                if (other.sector != selected->sector)
                    used.insert(other.assigned_reserves.begin(), other.assigned_reserves.end());
            auto actors = pick_reachable_reserves(board, reserve_pool, reach_cache, tile, selected->sector, 1, used);
            if (actors.empty()) continue;
            selected->mission = FrontMission::advance;
            selected->target = tile;
            selected->assigned_reserves = std::move(actors);
            variation.id = static_cast<int>(candidates.size());
            variation.label = "observed_objective_" + std::to_string(tile);
            if (add_candidate(std::move(variation))) break;
        }
    }

    // COA 6 (Situation-Driven): Converging multi-theater pincer assault when top-2 theaters both have reachable
    // offensive targets and sufficient combined force. Within a balanced operational indifference band
    // (no endangered key city and urgency gap <= 15), bounded-floor `strategic_bias_sector` designates main effort.
    if (secondary && primary.best_attack_target >= 0 && secondary->best_attack_target >= 0 &&
        static_cast<int>(candidates.size()) < config.max_candidates) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "converging_pincer_assault";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        const bool bias_leads_secondary =
            !defs.ai_ablation.legacy_eval(country) && secondary->summary.sector == nation.strategic_bias_sector &&
            primary.best_defend_city < 0 && (primary.summary.urgency - secondary->summary.urgency <= 15);
        const bool breakthrough_leads_secondary =
            !defs.ai_ablation.legacy_eval(country) && !defs.ai_ablation.lanchester_uncalibrated(country) &&
            primary.summary.suggested_mission != FrontMission::advance &&
            secondary->summary.suggested_mission == FrontMission::advance;
        const bool lead_secondary = bias_leads_secondary || breakthrough_leads_secondary;
        const std::size_t share_lead = reserve_pool.size() >= 2 ? (reserve_pool.size() + 1) / 2 : reserve_pool.size();
        std::vector<std::uint64_t> res0;
        std::vector<std::uint64_t> res1;
        if (lead_secondary) {
            res1 = pick_reachable_reserves(board, reserve_pool, reach_cache, secondary->best_attack_target,
                                           secondary->summary.sector, share_lead, committed);
            res0 = pick_reachable_reserves(
                board, reserve_pool, reach_cache, primary.best_attack_target, primary.summary.sector,
                reserve_pool.size() > committed.size() ? reserve_pool.size() - committed.size() : 0, committed);
        } else {
            res0 = pick_reachable_reserves(board, reserve_pool, reach_cache, primary.best_attack_target,
                                           primary.summary.sector, share_lead, committed);
            res1 = pick_reachable_reserves(
                board, reserve_pool, reach_cache, secondary->best_attack_target, secondary->summary.sector,
                reserve_pool.size() > committed.size() ? reserve_pool.size() - committed.size() : 0, committed);
        }
        c.directives.push_back(make_directive(
            primary, FrontMission::advance, primary.best_attack_target, lead_secondary ? 89 : 92,
            capped_floor(board, country, primary.summary.sector, avail, lead_secondary ? 80 : 85,
                         lead_secondary ? 26 : 28),
            std::move(res0)));
        c.directives.push_back(make_directive(
            *secondary, FrontMission::advance, secondary->best_attack_target, lead_secondary ? 93 : 88,
            capped_floor(board, country, secondary->summary.sector, avail, lead_secondary ? 85 : 80,
                         lead_secondary ? 28 : 26),
            std::move(res1)));
        for (std::size_t i = 2; i < ai_sectors.size(); ++i) {
            const auto [miss, tgt] = local_initiative_or_hold(ai_sectors[i], committed);
            c.directives.push_back(make_directive(ai_sectors[i], miss, tgt, 35, ResourceAmounts{}, {}));
        }
        add_candidate(std::move(c));
    }

    // COA Doctrine (Bounded-Floor Historical Dice Survival, V3.2 §5.2-5.3):
    // When StrategyRandom selected a concrete tertiary/maritime theater (`i >= 2`, beyond `primary` COA 0 and
    // `secondary` COA 2) and `primary` is not under existential capital siege, generate an explicit doctrine-aligned
    // COA so historical dice priors survive candidate generation across multi-theater empires.
    if (!defs.ai_ablation.legacy_eval(country) && ai_sectors.size() >= 3 &&
        static_cast<int>(candidates.size()) < config.max_candidates) {
        const bool primary_capital_siege =
            primary.best_defend_city >= 0 && board.tiles[primary.best_defend_city].construction &&
            (board.tiles[primary.best_defend_city].construction->capital_id >= 0 ||
             board.tiles[primary.best_defend_city].objective == 1);
        if (!primary_capital_siege) {
            std::size_t doc_idx = ai_sectors.size();
            for (std::size_t i = 2; i < ai_sectors.size(); ++i) {
                const auto& sec = ai_sectors[i];
                if (sec.best_attack_target < 0) continue;
                if (sec.summary.sector == nation.strategic_bias_sector ||
                    (nation.opening_doctrine == OpeningDoctrine::maritime_flank && sec.has_naval_force)) {
                    doc_idx = i;
                    break;
                }
            }
            if (doc_idx < ai_sectors.size()) {
                JointCandidate c;
                c.id = static_cast<int>(candidates.size());
                c.label = "doctrine_axis_focus";
                std::set<std::uint64_t> committed;
                ResourceAmounts avail = nation.resources;
                const auto& doc_sec = ai_sectors[doc_idx];
                auto res_doc = pick_reachable_reserves(
                    board, reserve_pool, reach_cache, doc_sec.best_attack_target, doc_sec.summary.sector,
                    std::max<std::size_t>(1, (reserve_pool.size() + 1) / 2), committed);
                c.directives.push_back(make_directive(
                    doc_sec, FrontMission::advance, doc_sec.best_attack_target, 96,
                    capped_floor(board, country, doc_sec.summary.sector, avail, 95, 32), std::move(res_doc)));
                for (std::size_t i = 0; i < ai_sectors.size(); ++i) {
                    if (i == doc_idx) continue;
                    const auto& sec = ai_sectors[i];
                    const auto [miss, tgt] = i == 0 ? fallback_hold(sec) : local_initiative_or_hold(sec, committed);
                    c.directives.push_back(make_directive(
                        sec, miss, tgt, std::max(15, 72 - 14 * static_cast<int>(i)),
                        capped_floor(board, country, sec.summary.sector, avail, 45, 16), {}));
                }
                add_candidate(std::move(c));
            }
        }
    }

    // COA 7 (Situation-Driven): Elastic depth defense with mobile counter-punch reserve when primary theater is heavily pressured.
    if (primary.depth_fallback_tile >= 0 && primary.summary.enemy_threat > 0 &&
        static_cast<int>(candidates.size()) < config.max_candidates) {
        JointCandidate c;
        c.id = static_cast<int>(candidates.size());
        c.label = "elastic_depth_counterpunch";
        std::set<std::uint64_t> committed;
        ResourceAmounts avail = nation.resources;
        const int depth_tgt = primary.best_defend_city >= 0 ? primary.best_defend_city : primary.depth_fallback_tile;
        const std::size_t keep_one = reserve_pool.size() > 1 ? reserve_pool.size() - 1 : reserve_pool.size();
        auto res0 = pick_reachable_reserves(board, reserve_pool, reach_cache, depth_tgt, primary.summary.sector,
                                            keep_one, committed);
        c.directives.push_back(make_directive(
            primary, FrontMission::defend, depth_tgt, 95,
            capped_floor(board, country, primary.summary.sector, avail, 75, 28), std::move(res0)));
        for (std::size_t i = 1; i < ai_sectors.size(); ++i) {
            const auto& sec = ai_sectors[i];
            const auto [miss, tgt] = fallback_hold(sec);
            c.directives.push_back(make_directive(sec, miss, tgt, std::max(15, 65 - 15 * static_cast<int>(i)),
                                                  capped_floor(board, country, sec.summary.sector, avail, 35, 12), {}));
        }
        add_candidate(std::move(c));
    }

    const size_t canonical_count = candidates.size();
    // Widen the root portfolio with actual reachable reserve allocations and legal mission targets.
    if (secondary && config.max_candidates > 1 && config.max_node_budget >= 64 &&
        !defs.ai_ablation.ismcts_disabled(country) && !defs.ai_ablation.legacy_eval(country) &&
        !defs.ai_ablation.ply1_only(country)) {
        const auto options = [&](const SectorData& sec) {
            std::vector<std::pair<FrontMission, int>> choices;
            for (auto choice : {std::pair{sec.summary.suggested_mission, sec.summary.target_tile}, fallback_hold(sec),
                                std::pair{FrontMission::advance, sec.best_attack_target},
                                std::pair{FrontMission::restore_supply, sec.interrupted_link_tile},
                                std::pair{sec.coalition.mission, sec.coalition.target}}) {
                if (choice.second >= 0 && std::find(choices.begin(), choices.end(), choice) == choices.end())
                    choices.push_back(choice);
            }
            return choices;
        };
        const auto primary_options = options(primary);
        const auto secondary_options = options(*secondary);
        const size_t limit = canonical_count + static_cast<size_t>(std::sqrt(config.max_node_budget) / 2);
        for (auto [m0, t0] : primary_options) for (auto [m1, t1] : secondary_options) {
            for (int assignment = 0; assignment < 3 && candidates.size() < limit; ++assignment) {
                std::set<std::uint64_t> assigned;
                auto funds = nation.resources;
                auto c = candidates.front();
                c.id = static_cast<int>(candidates.size());
                c.label = "joint_missions_" + std::to_string(c.id);
                c.directives[0] = make_directive(primary, m0, t0, 95, capped_floor(board, country, primary.summary.sector, funds, 85, 30),
                    pick_reachable_reserves(board, reserve_pool, reach_cache, t0, primary.summary.sector,
                        assignment == 0 ? reserve_pool.size() : assignment == 1 ? 1 : 0, assigned));
                c.directives[1] = make_directive(*secondary, m1, t1, 82, capped_floor(board, country, secondary->summary.sector, funds, 55, 20),
                    pick_reachable_reserves(board, reserve_pool, reach_cache, t1, secondary->summary.sector,
                        assignment == 0 ? 0 : reserve_pool.size(), assigned));
                for (size_t i = 2; i < c.directives.size(); ++i) {
                    const auto& sector = ai_sectors[i];
                    const auto [mission, target] = local_initiative_or_hold(sector, assigned);
                    c.directives[i] = make_directive(sector, mission, target, 40,
                        capped_floor(board, country, sector.summary.sector, funds, 35, 12), {});
                }
                if (distinct_search || std::none_of(candidates.begin(), candidates.end(),
                    [&](const JointCandidate& existing) { return existing.directives == c.directives; })) {
                    add_candidate(std::move(c));
                }
            }
        }
    }
    trace.candidates = std::move(candidates);
    search_theater_actions(board, defs, battle.round, country, visible, belief, sector_data, reserve_pool, by_id,
                           reach_cache, config, canonical_count, trace, land_comp);
    if (!trace.chosen()) {
        trace.fell_back_to_local = true;
        trace.fallback_reason = "no_feasible_joint_candidate";
    }
    return trace;
}

void commit_theater_joint_candidate(CombatSnapshot& board, const CombatDefinitions& defs,
                                    const BattleRulesContext& battle, int country,
                                    const JointDecisionTrace& trace,
                                    const JointCandidate* chosen_override) {
    if (!board.city_industry || battle.command_centers.empty() || !board.countries.contains(country)) {
        return;
    }
    auto& nation = board.countries.at(country);
    nation.observed_contacts = trace.contacts;
    nation.sector_posture_prior = trace.sector_posture_priors;
    const auto visible = compute_theater_visibility(board, defs, country);
    const auto* chosen = chosen_override ? chosen_override : trace.chosen();
    const bool use_candidate = (chosen_override != nullptr) || (!trace.fell_back_to_local && chosen != nullptr);
    if (use_candidate && chosen != nullptr) {
        auto previous = std::move(nation.theater_directives);
        nation.theater_directives.clear();
        const TheaterDirective* lead = nullptr;
        for (const auto& dir : chosen->directives) {
            auto [it, inserted] = nation.theater_directives.emplace(dir.sector, dir);
            (void)inserted;
            const auto old = previous.find(dir.sector);
            if (old != previous.end() && old->second.target == dir.target && old->second.mission == dir.mission) {
                for (const auto id : dir.assigned_reserves) {
                    const auto departure = old->second.reserve_departures.find(id);
                    if (departure != old->second.reserve_departures.end())
                        it->second.reserve_departures.insert(*departure);
                }
            }
            if (!lead || it->second.priority > lead->priority) lead = &it->second;
        }
        if (lead != nullptr) {
            const FrontOrder prior_front = nation.front;
            auto& order = nation.front;
            order.expedition_ship = 0;
            order.expedition_transport = 0;
            if (order.mission != lead->mission || order.target != lead->target) {
                order.issued_round = battle.round;
                order.stalled = 0;
            }
            order.mission = lead->mission;
            order.target = lead->target;
            order.sector = lead->target < 0 ? -1 : lead->sector;
            order.reviewed_round = battle.round;
            if (!lead->assigned_reserves.empty() && lead->target >= 0 &&
                board.tiles[lead->target].country == country) {
                order.reserve_city = lead->target;
                order.reserve_unit = lead->assigned_reserves.front();
            } else {
                order.reserve_city = -1;
                order.reserve_unit = 0;
            }
            if (order.target >= 0 && order.target < board.grid.tile_count()) {
                const bool sea_tgt = board.tiles[order.target].terrain_id == 1;
                const bool protect_human = !nation.ai_controlled && board.player_sector >= 0;
                int nearest = board.grid.tile_count();
                for (int id : formation_tiles(board, country)) {
                    const auto& cell = board.tiles[id];
                    if (!cell.unit) continue;
                    if (protect_human && resolve_unit_sector(board, id, *cell.unit) == board.player_sector) continue;
                    const auto cat = defs.armies.at(cell.unit->definition_index).category;
                    const bool can_occupy =
                        cat != ArmyCategory::fort &&
                        (sea_tgt ? (cat == ArmyCategory::navy || cell.unit->transported)
                                 : (cat != ArmyCategory::navy && !cell.unit->transported && cell.terrain_id != 1));
                    if (can_occupy) nearest = std::min(nearest, board.grid.distance(id, order.target));
                }
                order.approach = nearest;
                if (prior_front.mission == order.mission && prior_front.target == order.target) {
                    order.stalled = nearest < prior_front.approach
                                        ? 0
                                        : prior_front.stalled + (battle.round != prior_front.reviewed_round ? 1 : 0);
                }
                if (!board.delegated_turn && order.mission == FrontMission::advance) {
                    assign_overseas_expedition(board, defs, country, prior_front, order, visible);
                }
            } else {
                order.approach = 0;
            }
        }
    } else {
        // Fallback preserves still-valid defending directives before handing off to enhanced local front planner.
        for (auto it = nation.theater_directives.begin(); it != nation.theater_directives.end();) {
            const bool valid_defense = it->second.mission == FrontMission::defend && it->second.target >= 0 &&
                                       it->second.target < board.grid.tile_count() &&
                                       board.tiles[it->second.target].country == country;
            if (valid_defense) {
                it->second.reviewed_round = battle.round;
                ++it;
            } else {
                it = nation.theater_directives.erase(it);
            }
        }
        if (!board.delegated_turn) {
            const FrontOrder prior_front = nation.front;
            const auto best = std::max_element(trace.summaries.begin(), trace.summaries.end(),
                [](const auto& a, const auto& b) { return a.urgency < b.urgency; });
            FrontOrder local{};
            if (best != trace.summaries.end() && best->target_tile >= 0) {
                local.target = best->target_tile;
                local.sector = best->sector;
                local.mission = best->suggested_mission;
            }
            local.issued_round = local.reviewed_round = battle.round;
            if (local.target >= 0 && local.mission == FrontMission::advance) {
                local.approach = board.grid.tile_count();
                assign_overseas_expedition(board, defs, country, prior_front, local, visible);
            }
            nation.front = local;
        }
    }
    // Unconditional FrontOrder expedition/reserve invariant guard across all branches (including delegated_turn).
    if (nation.front.target < 0 || nation.front.mission != FrontMission::advance) {
        nation.front.expedition_ship = 0;
        nation.front.expedition_transport = 0;
    }
    if (nation.front.expedition_ship == nation.front.reserve_unit) nation.front.expedition_ship = 0;
    if (nation.front.expedition_transport == nation.front.reserve_unit ||
        nation.front.expedition_transport == nation.front.expedition_ship) {
        nation.front.expedition_transport = 0;
    }
    if (nation.front.target < 0) {
        nation.front.sector = -1;
        nation.front.reserve_city = -1;
        nation.front.reserve_unit = 0;
    }
}

JointDecisionTrace apply_theater_joint_plan(CombatSnapshot& board, const CombatDefinitions& defs,
                                            const BattleRulesContext& battle, int country,
                                            const JointSearchConfig& config) {
    auto trace = evaluate_theater_joint_tree(board, defs, battle, country, config);
    commit_theater_joint_candidate(board, defs, battle, country, trace, nullptr);
    return trace;
}

std::optional<FrontOrder> directive_front_order(const CombatSnapshot& board, const CombatDefinitions& defs,
                                                int country, const CombatUnitSnapshot& unit) {
    const auto found_country = board.countries.find(country);
    if (found_country == board.countries.end()) return std::nullopt;
    const auto& nation = found_country->second;
    if (nation.theater_directives.empty()) return std::nullopt;
    const TheaterDirective* governing = nullptr;
    bool assigned_as_reserve = false;
    if (unit.identity != 0) {
        for (const auto& [sector, dir] : nation.theater_directives) {
            (void)sector;
            if (std::find(dir.assigned_reserves.begin(), dir.assigned_reserves.end(), unit.identity) !=
                dir.assigned_reserves.end()) {
                governing = &dir;
                assigned_as_reserve = true;
                break;
            }
        }
        if (!assigned_as_reserve && nation.front.mission == FrontMission::advance && nation.front.target >= 0 &&
            (unit.identity == nation.front.expedition_ship || unit.identity == nation.front.expedition_transport)) {
            return nation.front;
        }
    }
    if (!governing && unit.command_sector >= 0) {
        if (const auto found = nation.theater_directives.find(unit.command_sector);
            found != nation.theater_directives.end()) {
            governing = &found->second;
        }
    }
    if (!governing || governing->target < 0 || governing->target >= board.grid.tile_count()) return std::nullopt;
    const auto cat = defs.armies.at(unit.definition_index).category;
    if (cat == ArmyCategory::navy && board.tiles[governing->target].terrain_id != 1) {
        return std::nullopt;
    }
    FrontOrder order;
    order.mission = governing->mission;
    order.target = governing->target;
    order.sector = governing->sector;
    order.issued_round = governing->committed_round;
    order.reviewed_round = governing->reviewed_round;
    if (order.mission == FrontMission::advance && order.target == nation.front.target) {
        order.approach = nation.front.approach;
        order.expedition_ship = nation.front.expedition_ship;
        order.expedition_transport = nation.front.expedition_transport;
    }
    if (assigned_as_reserve && governing->mission == FrontMission::defend && governing->target >= 0 &&
        governing->target < board.grid.tile_count() && board.tiles[governing->target].country == country) {
        order.reserve_city = governing->target;
        order.reserve_unit = unit.identity;
    }
    return order;
}

const char* theater_reserve_status(const TheaterDirective& directive, std::uint64_t identity, int tile) {
    if (tile < 0) return "unavailable";
    if (tile == directive.target) return "arrived";
    const auto start = directive.reserve_departures.find(identity);
    if (start != directive.reserve_departures.end() && start->second != tile) return "in_transit";
    return "committed";
}

bool unit_reserved_in_directives(const CombatCountrySnapshot& nation, std::uint64_t identity) {
    if (identity == 0) return false;
    for (const auto& [sector, dir] : nation.theater_directives) {
        (void)sector;
        if (std::find(dir.assigned_reserves.begin(), dir.assigned_reserves.end(), identity) !=
            dir.assigned_reserves.end()) {
            return true;
        }
    }
    return false;
}

bool is_enemy_unit_known_at(const CombatSnapshot& board, int country, const std::vector<std::uint8_t>& visible,
                            int tile) {
    if (tile < 0 || static_cast<std::size_t>(tile) >= board.tiles.size()) return false;
    if (!board.city_industry) return true;
    if (static_cast<std::size_t>(tile) < visible.size() && visible[tile] > 0) return true;
    const auto it = board.countries.find(country);
    if (it == board.countries.end()) return false;
    for (const auto& [cid, last] : it->second.observed_contacts) {
        (void)cid;
        if (last.last_tile == tile && countries_hostile(board, country, last.owner)) return true;
    }
    return false;
}

int query_epistemic_enemy_unit_strength(const CombatSnapshot& board, int country,
                                        const std::vector<std::uint8_t>& visible, int tile, int current_round) {
    if (tile < 0 || static_cast<std::size_t>(tile) >= board.tiles.size()) return 0;
    if (!board.city_industry) {
        const auto& cell = board.tiles[tile];
        return (cell.unit && tile_hostile_to(board, country, cell)) ? cell.unit->strength : 0;
    }
    if (static_cast<std::size_t>(tile) < visible.size() && visible[tile] > 0) {
        const auto& cell = board.tiles[tile];
        return (cell.unit && tile_hostile_to(board, country, cell)) ? cell.unit->strength : 0;
    }
    const auto it = board.countries.find(country);
    if (it == board.countries.end()) return 0;
    int total = 0;
    for (const auto& [cid, last] : it->second.observed_contacts) {
        (void)cid;
        if (last.last_tile != tile || !countries_hostile(board, country, last.owner)) continue;
        const std::int64_t age =
            current_round > 0 ? std::max<std::int64_t>(1, static_cast<std::int64_t>(current_round) - last.seen_round) : 1;
        total = sat_add_int(total, static_cast<std::int64_t>(std::max(0, last.strength)) / (1 + age));
    }
    return total;
}

std::vector<SubFrontFeatureSample> extract_theater_combat_samples(
    const CombatSnapshot& board, const CombatDefinitions& defs, const BattleRulesContext& battle, int country,
    std::optional<FrontMission> override_mission, int override_sector) {
    std::vector<SubFrontFeatureSample> samples;
    if (battle.command_centers.empty() || !board.countries.contains(country)) return samples;
    const auto& nation = board.countries.at(country);
    const auto visible = compute_theater_visibility(board, defs, country);
    const auto belief = build_theater_belief_state(board, defs, battle, country, visible);
    const auto reserve_pool = collect_reserve_pool(board, defs, country, visible, nation.theater_directives);
    ReachabilityCache routes(board, defs, visible, 2);
    const auto land_comp = compute_dry_land_components(board);
    const auto sector_data =
        build_sector_summaries(board, defs, battle, country, reserve_pool, visible, belief, routes, land_comp);

    for (const auto& sec : sector_data) {
        if (sec.summary.player_owned) continue;
        if (override_sector >= 0 && sec.summary.sector != override_sector) continue;
        const int n_sf = std::clamp(sec.summary.subfront_count, 1, 2);
        const int pri_idx = std::clamp(sec.summary.primary_subfront, 0, n_sf - 1);
        const auto dir_it = nation.theater_directives.find(sec.summary.sector);

        int cmd_atk = 0;
        int cmd_def = 0;
        if (sec.commander.lead_commander_id >= 0) {
            cmd_atk = static_cast<int>(sec.commander.traits.risk_appetite) * 6 + sec.commander.command_alignment / 3;
            cmd_def = static_cast<int>(sec.commander.traits.retreat_threshold) * 5 + sec.commander.experience_stability / 2;
        }

        for (int k = 0; k < n_sf; ++k) {
            const auto& sf = sec.summary.subfronts[static_cast<std::size_t>(k)];
            if (sf.own_strength <= 0) continue;
            const bool contested =
                sf.enemy_strength > 0 || (sf.target_tile >= 0 && sf.best_target_distance <= 10) || sf.city_threatened;
            if (!contested) continue;

            FrontMission miss = sf.suggested_mission;
            if (override_mission.has_value() && k == pri_idx) {
                miss = *override_mission;
            } else if (dir_it != nation.theater_directives.end() && k == pri_idx) {
                miss = dir_it->second.mission;
            }

            const int hex_speed = std::max(2, sec.lead_own_movement / 2);
            const int march_turns = std::max(1, (sf.best_target_distance + hex_speed - 1) / hex_speed);
            const int other_foe =
                (n_sf == 2) ? sec.summary.subfronts[static_cast<std::size_t>(1 - k)].enemy_strength : 0;
            const int prior_foe = sec.subfront_target_unobserved_prior[static_cast<std::size_t>(k)];
            const bool sup_cut = sec.has_interrupted_link && (k == pri_idx);

            SubFrontFeatureSample sample{};
            sample.sector = sec.summary.sector;
            sample.subfront_index = k;
            sample.own_strength = sf.own_strength;
            sample.enemy_strength = sf.enemy_strength;
            sample.target_tile = sf.target_tile;
            sample.key_city_tile = sf.key_city_tile;
            sample.city_threatened = sf.city_threatened;
            sample.mission = miss;
            sample.depth_fallback_tile = sf.geometry.depth_fallback_tile;
            if (sf.target_tile >= 0 && sf.target_tile < board.grid.tile_count()) {
                const auto& tc = board.tiles[static_cast<std::size_t>(sf.target_tile)];
                sample.target_was_hostile_city =
                    tc.construction.has_value() && tc.construction->type != 4 && tc.country.has_value() &&
                    countries_hostile(board, country, *tc.country);
                sample.initial_target_owner = sample.target_was_hostile_city ? *tc.country : -1;
                sample.target_was_hostile_unit =
                    is_tile_directly_visible(board, visible, sf.target_tile) && tc.unit.has_value() &&
                    tc.force_country().has_value() && countries_hostile(board, country, *tc.force_country());
            }
            sample.features = build_subfront_combat_features(
                sf, miss, (k == pri_idx ? cmd_atk : 0), (k == pri_idx ? cmd_def : 0), march_turns, sup_cut,
                sec.subfront_isolated_units[static_cast<std::size_t>(k)], n_sf, other_foe, prior_foe);

            const bool land_target =
                sf.target_tile >= 0 && sf.target_tile < board.grid.tile_count() &&
                board.tiles[static_cast<std::size_t>(sf.target_tile)].terrain_id != 1;
            const bool pure_naval_vs_land =
                miss == FrontMission::advance && land_target && sf.own_arms.total_land_strength() <= 0 &&
                sf.own_arms.navy_strength > 0;
            const auto lanch = compute_legacy_lanchester_pred(sf, miss, prior_foe, march_turns, pure_naval_vs_land);
            sample.lanch_p_cap = lanch.p_cap;
            sample.lanch_p_hold = lanch.p_hold;
            sample.lanch_own_loss = lanch.own_loss;
            sample.lanch_foe_loss = lanch.foe_loss;
            sample.own_units = sec.subfront_own_unit_ids[static_cast<std::size_t>(k)];
            sample.enemy_units = sec.subfront_visible_enemy_ids[static_cast<std::size_t>(k)];
            sample.initial_owned_cities = sec.subfront_owned_cities[static_cast<std::size_t>(k)];
            samples.push_back(std::move(sample));
        }
    }
    return samples;
}

} // namespace ew4::rules
