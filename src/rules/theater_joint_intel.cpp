#include "rules/theater_joint_internal.hpp"
#include "rules/ai_coastal.hpp"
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

namespace ew4::rules::theater_joint_detail {

std::vector<SectorData> build_sector_summaries(const CombatSnapshot& board, const CombatDefinitions& defs,
                                               const BattleRulesContext& battle, int country,
                                               const std::vector<ReserveUnit>& reserve_pool,
                                               const std::vector<std::uint8_t>& visible,
                                               const TheaterBeliefState& belief, ReachabilityCache& routes,
                                               const std::vector<int>& land_comp,
                                               bool split_player_sector,
                                               int only_sector,
                                               const SeaTopology* precomputed_sea_topo) {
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
                      [omit_ids = defs.ai_ablation.operator_trial.plan_without_unit_ids(country)]
                      (const SectorActor& a, const SectorActor& b) {
                          if (a.strength != b.strength) return a.strength > b.strength;
                          return omit_ids ? a.tile < b.tile : a.id < b.id;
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
            if (only_sector >= 0 && s != only_sector) continue;
            auto& sec = sectors[static_cast<std::size_t>(s)];
            if (sec.has_interrupted_link) continue;
            // Find highest-strength isolated own land unit in this sector.
            int iso_tile = -1;
            int iso_strength = 0;
            for (const auto& ou : sec_own_units[static_cast<std::size_t>(s)]) {
                if (ou.category == ArmyCategory::navy || ou.category == ArmyCategory::fort) continue;
                // Filter before comparing strength so an embarked regiment
                // cannot displace the land formation whose route is cut.
                if (CandidateDecision::active(country) ? board.tiles[ou.tile].terrain_id == 1 : ou.transported)
                    continue;
                if (ou.isolated && ou.strength > iso_strength) {
                    iso_strength = ou.strength;
                    iso_tile = ou.tile;
                }
            }
            if (iso_tile < 0 || board.tiles[static_cast<std::size_t>(iso_tile)].terrain_id == 1) continue;

            // Collect working own (cost 0) and allied (cost 1) supply hubs within land_limit (8) hexes of `iso_tile`.
            constexpr int kLandSupplyLimit = theater_land_supply_limit;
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

    std::optional<SeaTopology> local_sea_topo;
    if (!precomputed_sea_topo) local_sea_topo = compute_sea_topology(board);
    const SeaTopology& sea_topo = precomputed_sea_topo ? *precomputed_sea_topo : *local_sea_topo;

    // Track genuine local enemy pressure around friendly cities (matching local distance<=3
    // and weighing allied coalition units nearby so strongly screened allies stay on offense).
    for (auto& city : own_cities) {
        if (only_sector >= 0 && city.sector != only_sector) continue;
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
                    if (!sea_can_reach_within_range(board, sea_topo, foe.tile, city.tile, foe_min_r, foe_max_r)) {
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

    // Precompute entry-legal navigable sea tiles each dry landmass component and sector fleet borders,
    // deduplicating by component on symmetric boards (O(1)) and keeping exact tiles on asymmetric sea masks.
    int max_land_comp = -1;
    for (int c : land_comp) {
        if (c > max_land_comp) max_land_comp = c;
    }
    auto push_sea_rep = [&](std::vector<int>& dst, int sea_tile) {
        const int sc = sea_topo.comp[static_cast<std::size_t>(sea_tile)];
        if (sc < 0) return;
        for (int prev : dst) {
            if (sea_topo.has_asymmetric ? (prev == sea_tile) : (sea_topo.comp[static_cast<std::size_t>(prev)] == sc)) {
                return;
            }
        }
        dst.push_back(sea_tile);
    };
    std::vector<std::vector<int>> land_comp_seas(static_cast<std::size_t>(std::max(0, max_land_comp + 1)));
    for (int t = 0; t < board.grid.tile_count(); ++t) {
        const int lc = land_comp[static_cast<std::size_t>(t)];
        if (lc < 0) continue;
        const auto nbrs = board.grid.neighbors(t);
        auto& seas = land_comp_seas[static_cast<std::size_t>(lc)];
        for (int dir = 0; dir < 6; ++dir) {
            const int nb = nbrs[static_cast<std::size_t>(dir)];
            if (nb < 0 || sea_topo.comp[static_cast<std::size_t>(nb)] < 0) continue;
            const int opp = (dir + 3) % 6;
            if ((board.tiles[static_cast<std::size_t>(nb)].sea_blocked_edges & (1u << opp)) != 0) continue;
            push_sea_rep(seas, nb);
        }
    }
    std::vector<std::vector<int>> sector_navy_seas(static_cast<std::size_t>(sector_count));
    for (int s = 0; s < sector_count; ++s) {
        auto& nseas = sector_navy_seas[static_cast<std::size_t>(s)];
        for (const auto& ou : sec_own_units[static_cast<std::size_t>(s)]) {
            if (ou.category != ArmyCategory::navy && !ou.transported) continue;
            if (ou.tile >= 0 && ou.tile < board.grid.tile_count()) push_sea_rep(nseas, ou.tile);
        }
    }
    const bool has_embark_card = defs.cards.contains(46);
    auto tile_adjacent_to_tgt_sea = [&](int tile, const std::vector<int>& tgt_seas) -> bool {
        std::vector<int> adj;
        const auto nbrs = board.grid.neighbors(tile);
        for (int dir = 0; dir < 6; ++dir) {
            const int nb = nbrs[static_cast<std::size_t>(dir)];
            if (nb < 0 || sea_topo.comp[static_cast<std::size_t>(nb)] < 0) continue;
            const int opp = (dir + 3) % 6;
            if ((board.tiles[static_cast<std::size_t>(nb)].sea_blocked_edges & (1u << opp)) != 0) continue;
            push_sea_rep(adj, nb);
        }
        return sea_sources_can_reach_any(board, sea_topo, adj, tgt_seas);
    };

    for (auto& sec : sectors) {
        const int s = sec.summary.sector;
        if (only_sector >= 0 && s != only_sector) continue;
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
                        push_sea_rep(tgt_seas, nb);
                    }
                }
            }
            const bool tgt_coastal = !tgt_seas.empty();
            const bool sec_has_tgt_navy =
                sec.has_naval_force && !tgt_seas.empty() &&
                sea_sources_can_reach_any(board, sea_topo, sector_navy_seas[static_cast<std::size_t>(s)], tgt_seas);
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
                                lc >= 0 && sea_sources_can_reach_any(
                                               board, sea_topo, land_comp_seas[static_cast<std::size_t>(lc)], tgt_seas);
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
                                sea_sources_can_reach_any(board, sea_topo,
                                                          land_comp_seas[static_cast<std::size_t>(ally_comp)],
                                                          tgt_seas);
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
                    if (!sea_can_reach_within_range(board, sea_topo, foe.tile, tgt.tile, foe_min_r, foe_max_r)) {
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
        if (only_sector >= 0 && sec.summary.sector != only_sector) continue;
        if (sec.summary.own_units > 0 || sec.summary.key_city >= 0 || sec.has_interrupted_link ||
            sec.summary.player_owned) {
            const auto si = static_cast<std::size_t>(sec.summary.sector);
            const bool filtered_disconnected =
                populate_sector_scsa_subfronts(board, defs, battle, country, visible, land_comp, sea_topo,
                                               sec_own_units[si], sec_cities[si], sec_enemies[si], sec_targets[si],
                                               sec_allies[si], routes, sec, split_player_sector);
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

} // namespace ew4::rules::theater_joint_detail
