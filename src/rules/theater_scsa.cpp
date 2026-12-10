#include "rules/theater_scsa.hpp"

#include "rules/ai_allegiance.hpp"
#include "rules/theater_reachability.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <tuple>

namespace ew4::rules {
namespace {

int sat_add_int(int a, std::int64_t b) noexcept {
    const std::int64_t sum = static_cast<std::int64_t>(a) + b;
    return static_cast<int>(std::clamp<std::int64_t>(sum, 0, std::numeric_limits<int>::max()));
}

} // namespace

ScsaPartitionResult partition_sector_scsa_subfronts(
    const CombatSnapshot& board, const CombatDefinitions& defs, const BattleRulesContext& battle, int country,
    const std::vector<std::uint8_t>& visible, const std::vector<int>& land_comp, const ScsaSectorInput& sector_in,
    const std::vector<ScsaOwnUnit>& sec_own_units, const std::vector<ScsaFriendlyCity>& sec_cities,
    const std::vector<ScsaEnemyUnit>& sec_enemies, const std::vector<ScsaTargetSite>& sec_targets,
    const std::vector<ScsaAlliedUnit>& sec_allies,
    theater_search::ReachabilityCache* routes,
    const SeaTopology* sea_topo) {
    ScsaPartitionResult out{};
    const int s = sector_in.sector;
    const bool allow_split = !defs.ai_ablation.scsa_subfronts_disabled(country) &&
                             !defs.ai_ablation.legacy_eval(country) && !sector_in.player_owned;

    // Collect operational anchor points (own units + own cities in sector s) for bounded K<=2 clustering.
    struct AnchorPoint {
        int tile = -1;
        int comp = -1;
        int weight = 1;
        bool is_city = false;
    };
    std::vector<AnchorPoint> anchors;
    anchors.reserve(sec_own_units.size() + sec_cities.size());
    for (const auto& u : sec_own_units) {
        const int comp = (u.tile >= 0 && u.tile < board.grid.tile_count() &&
                          board.tiles[static_cast<std::size_t>(u.tile)].terrain_id != 1)
                             ? land_comp[static_cast<std::size_t>(u.tile)]
                             : -1;
        anchors.push_back({u.tile, comp, std::max(1, u.strength), false});
    }
    for (const auto& c : sec_cities) {
        const int comp = (c.tile >= 0 && c.tile < board.grid.tile_count() &&
                          board.tiles[static_cast<std::size_t>(c.tile)].terrain_id != 1)
                             ? land_comp[static_cast<std::size_t>(c.tile)]
                             : -1;
        anchors.push_back({c.tile, comp, std::max(20, c.value * 2), true});
    }

    int seed0 = -1;
    int seed1 = -1;
    int forced_comp0 = -1;
    int forced_comp1 = -1;
    bool candidate_split = false;

    if (allow_split && anchors.size() >= 2) {
        // Check 1: Forced split across distinct dry-land connected components (land_comp).
        std::map<int, std::pair<std::int64_t, int>> comp_best; // comp -> (total_weight, rep_tile)
        std::map<int, int> comp_rep_weight;
        for (const auto& a : anchors) {
            if (a.comp < 0) continue;
            auto& entry = comp_best[a.comp];
            entry.first += a.weight;
            if (!comp_rep_weight.contains(a.comp) || a.weight > comp_rep_weight[a.comp]) {
                comp_rep_weight[a.comp] = a.weight;
                entry.second = a.tile;
            }
        }
        if (comp_best.size() >= 2) {
            std::vector<std::tuple<std::int64_t, int, int>> ranked; // (total_weight, comp, rep_tile)
            for (const auto& [comp_id, wr] : comp_best) {
                ranked.emplace_back(wr.first, comp_id, wr.second);
            }
            std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
                return std::tie(std::get<0>(b), std::get<1>(a)) < std::tie(std::get<0>(a), std::get<1>(b));
            });
            forced_comp0 = std::get<1>(ranked[0]);
            seed0 = std::get<2>(ranked[0]);
            forced_comp1 = std::get<1>(ranked[1]);
            seed1 = std::get<2>(ranked[1]);
            candidate_split = true;
        }

        // Check 2: Diameter split (Delta_max = 8 hexes) with deterministic 2-medoid refinement (hard cap K_max = 2).
        if (!candidate_split) {
            int max_d = -1;
            int far_a = -1;
            int far_b = -1;
            for (std::size_t i = 0; i < anchors.size(); ++i) {
                for (std::size_t j = i + 1; j < anchors.size(); ++j) {
                    const int d = board.grid.distance(anchors[i].tile, anchors[j].tile);
                    if (d > max_d ||
                        (d == max_d && std::tie(anchors[i].tile, anchors[j].tile) < std::tie(far_a, far_b))) {
                        max_d = d;
                        far_a = anchors[i].tile;
                        far_b = anchors[j].tile;
                    }
                }
            }
            if (max_d > 8 && far_a >= 0 && far_b >= 0) {
                seed0 = std::min(far_a, far_b);
                seed1 = std::max(far_a, far_b);
                std::array<std::vector<std::size_t>, 2> cl{};
                for (std::size_t i = 0; i < anchors.size(); ++i) {
                    const int d0 = board.grid.distance(anchors[i].tile, seed0);
                    const int d1 = board.grid.distance(anchors[i].tile, seed1);
                    cl[d0 <= d1 ? 0 : 1].push_back(i);
                }
                for (int k = 0; k < 2; ++k) {
                    if (cl[static_cast<std::size_t>(k)].size() <= 1) continue;
                    std::int64_t best_cost = std::numeric_limits<std::int64_t>::max();
                    int best_med = (k == 0 ? seed0 : seed1);
                    for (std::size_t cand_i : cl[static_cast<std::size_t>(k)]) {
                        std::int64_t cost = 0;
                        for (std::size_t other_i : cl[static_cast<std::size_t>(k)]) {
                            cost += static_cast<std::int64_t>(anchors[other_i].weight) *
                                    board.grid.distance(anchors[cand_i].tile, anchors[other_i].tile);
                        }
                        if (cost < best_cost || (cost == best_cost && anchors[cand_i].tile < best_med)) {
                            best_cost = cost;
                            best_med = anchors[cand_i].tile;
                        }
                    }
                    if (k == 0) seed0 = best_med;
                    else seed1 = best_med;
                }
                if (board.grid.distance(seed0, seed1) > 8) {
                    candidate_split = true;
                }
            }
        }
    }

    auto assign_cluster = [&](int tile, bool two_way) -> int {
        if (!two_way || tile < 0 || tile >= board.grid.tile_count()) return 0;
        if (forced_comp0 >= 0 && forced_comp1 >= 0 &&
            board.tiles[static_cast<std::size_t>(tile)].terrain_id != 1) {
            const int c = land_comp[static_cast<std::size_t>(tile)];
            if (c == forced_comp0) return 0;
            if (c == forced_comp1) return 1;
        }
        const int d0 = board.grid.distance(tile, seed0);
        const int d1 = board.grid.distance(tile, seed1);
        return d0 <= d1 ? 0 : 1;
    };

    auto build_subfronts_for_mode = [&](bool two_way) {
        const int count = two_way ? 2 : 1;
        ScsaPartitionResult res{};
        res.subfront_count = count;
        std::array<std::int64_t, 2> own_hp{0, 0}, own_mhp{0, 0};
        std::array<std::int64_t, 2> foe_hp{0, 0}, foe_mhp{0, 0};
        std::array<std::int64_t, 2> obs_foe_hp{0, 0}, obs_foe_mhp{0, 0};
        std::array<int, 2> max_city_threat{0, 0};
        std::array<int, 2> best_def_val{0, 0};
        std::array<int, 2> best_tgt_score{std::numeric_limits<int>::min(), std::numeric_limits<int>::min()};
        std::array<int, 2> strong_own_tile{-1, -1};
        std::array<int, 2> strong_own_hp{0, 0};
        std::array<int, 2> strong_own_land_tile{-1, -1};
        std::array<int, 2> strong_own_land_hp{0, 0};
        std::array<int, 2> comp_defend_city{-1, -1};
        std::array<int, 2> comp_def_val{0, 0};
        std::array<int, 2> comp_key_city{-1, -1};
        std::array<int, 2> comp_key_val{0, 0};
        std::array<int, 2> comp_strong_own{-1, -1};
        std::array<int, 2> comp_strong_hp{0, 0};
        std::array<int, 2> strong_foe_tile{-1, -1};
        std::array<int, 2> strong_foe_hp{0, 0};
        std::array<std::vector<int>, 2> vis_foe_tiles{};
        std::array<std::vector<int>, 2> con_foe_tiles{};

        const bool has_forced_comps = two_way && forced_comp0 >= 0 && forced_comp1 >= 0;
        const std::array<int, 2> forced_comps{forced_comp0, forced_comp1};

        for (int k = 0; k < count; ++k) {
            res.subfronts[static_cast<std::size_t>(k)].subfront_index = k;
            res.subfronts[static_cast<std::size_t>(k)].intel_confidence = sector_in.intel_confidence;
        }

        for (const auto& u : sec_own_units) {
            const bool is_dry = u.tile >= 0 && u.tile < board.grid.tile_count() &&
                                board.tiles[static_cast<std::size_t>(u.tile)].terrain_id != 1;
            const int u_comp = is_dry ? land_comp[static_cast<std::size_t>(u.tile)] : -1;
            if (has_forced_comps && is_dry && !u.transported && u.category != ArmyCategory::navy && u_comp >= 0 &&
                u_comp != forced_comp0 && u_comp != forced_comp1) {
                continue;
            }
            const int k = assign_cluster(u.tile, two_way);
            const auto ks = static_cast<std::size_t>(k);
            auto& sf = res.subfronts[ks];
            sf.own_strength = sat_add_int(sf.own_strength, u.strength);
            ++sf.own_units;
            if (u.isolated) ++res.isolated_units[ks];
            add_unit_to_arms(sf.own_arms, own_hp[ks], own_mhp[ks], u.category, u.strength, u.max_strength, u.equipment);
            if (u.strength > strong_own_hp[ks]) {
                strong_own_hp[ks] = u.strength;
                strong_own_tile[ks] = u.tile;
            }
            if (is_dry && u.strength > strong_own_land_hp[ks]) {
                strong_own_land_hp[ks] = u.strength;
                strong_own_land_tile[ks] = u.tile;
            }
            if (has_forced_comps && is_dry && u_comp == forced_comps[ks] && u.strength > comp_strong_hp[ks]) {
                comp_strong_hp[ks] = u.strength;
                comp_strong_own[ks] = u.tile;
            }
            if (u.identity != 0) res.own_unit_ids[ks].emplace_back(u.identity, u.strength);
        }

        for (const auto& c : sec_cities) {
            const bool is_dry = c.tile >= 0 && c.tile < board.grid.tile_count() &&
                                board.tiles[static_cast<std::size_t>(c.tile)].terrain_id != 1;
            const int c_comp = is_dry ? land_comp[static_cast<std::size_t>(c.tile)] : -1;
            if (has_forced_comps && is_dry && c_comp >= 0 && c_comp != forced_comp0 && c_comp != forced_comp1) {
                continue;
            }
            const int k = assign_cluster(c.tile, two_way);
            const auto ks = static_cast<std::size_t>(k);
            auto& sf = res.subfronts[ks];
            ++res.owned_cities[ks];
            const bool on_forced_comp = has_forced_comps && is_dry && c_comp == forced_comps[ks];
            if (c.value > sf.key_city_value) {
                sf.key_city_value = c.value;
                sf.key_city_tile = c.tile;
            }
            if (on_forced_comp && c.value > comp_key_val[ks]) {
                comp_key_val[ks] = c.value;
                comp_key_city[ks] = c.tile;
            }
            if (c.threatened) {
                sf.city_threatened = true;
                max_city_threat[ks] = std::max(max_city_threat[ks], c.nearby_enemy);
                const int w = c.value + std::min(120, c.nearby_enemy / 2);
                if (sf.best_defend_city < 0 || w > best_def_val[ks]) {
                    best_def_val[ks] = w;
                    sf.best_defend_city = c.tile;
                }
                if (on_forced_comp && (comp_defend_city[ks] < 0 || w > comp_def_val[ks])) {
                    comp_def_val[ks] = w;
                    comp_defend_city[ks] = c.tile;
                }
            }
        }

        for (const auto& tgt : sec_targets) {
            const int k = assign_cluster(tgt.tile, two_way);
            const auto ks = static_cast<std::size_t>(k);
            auto& sf = res.subfronts[ks];
            if (tgt.score > best_tgt_score[ks]) {
                best_tgt_score[ks] = tgt.score;
                sf.target_tile = tgt.tile;
                sf.attack_target_value = tgt.value;
                sf.best_target_distance = tgt.min_d;
                res.target_unobserved_prior[ks] = tgt.unobserved_prior;
            }
        }

        for (int k = 0; k < count; ++k) {
            const auto ks = static_cast<std::size_t>(k);
            auto& sf = res.subfronts[ks];
            if (has_forced_comps) {
                if (comp_defend_city[ks] >= 0) sf.anchor_tile = comp_defend_city[ks];
                else if (comp_key_city[ks] >= 0) sf.anchor_tile = comp_key_city[ks];
                else if (comp_strong_own[ks] >= 0) sf.anchor_tile = comp_strong_own[ks];
                else sf.anchor_tile = (k == 0 ? seed0 : seed1);
            } else {
                if (sf.best_defend_city >= 0) sf.anchor_tile = sf.best_defend_city;
                else if (sf.key_city_tile >= 0) sf.anchor_tile = sf.key_city_tile;
                else if (strong_own_land_tile[ks] >= 0) sf.anchor_tile = strong_own_land_tile[ks];
                else if (strong_own_tile[ks] >= 0) sf.anchor_tile = strong_own_tile[ks];
                else if (sf.target_tile >= 0) sf.anchor_tile = sf.target_tile;
                else sf.anchor_tile = battle.command_centers[static_cast<std::size_t>(s)];
            }

            if (sf.anchor_tile >= 0 && sf.anchor_tile < board.grid.tile_count() &&
                board.tiles[static_cast<std::size_t>(sf.anchor_tile)].terrain_id != 1) {
                sf.land_component = land_comp[static_cast<std::size_t>(sf.anchor_tile)];
            } else {
                sf.land_component = -1;
            }
        }

        const bool opt_ally_reach = defs.ai_ablation.operator_trial.coord_ally_reachability(country);
        for (const auto& al : sec_allies) {
            const bool land_bound = al.tile >= 0 && al.tile < board.grid.tile_count() &&
                                    board.tiles[static_cast<std::size_t>(al.tile)].terrain_id != 1 && !al.transported &&
                                    al.category != ArmyCategory::navy;
            const int al_comp = land_bound ? land_comp[static_cast<std::size_t>(al.tile)] : -1;
            int k = assign_cluster(al.tile, two_way);
            if (two_way && al_comp >= 0) {
                const bool m0 = (res.subfronts[0].land_component == al_comp);
                const bool m1 = (res.subfronts[1].land_component == al_comp);
                if (m0 && !m1) k = 0;
                else if (m1 && !m0) k = 1;
            }
            auto can_support_subfront = [&](int idx) -> bool {
                const auto& cand_sf = res.subfronts[static_cast<std::size_t>(idx)];
                if (opt_ally_reach) {
                    const bool has_anchor =
                        cand_sf.anchor_tile >= 0 && cand_sf.anchor_tile < board.grid.tile_count();
                    const bool has_target =
                        cand_sf.target_tile >= 0 && cand_sf.target_tile < board.grid.tile_count() &&
                        cand_sf.target_tile != cand_sf.anchor_tile;
                    if (!has_anchor && !has_target) return true;
                    const auto ref_reachable = [&](int ref_tile) -> bool {
                        const auto& rcell = board.tiles[static_cast<std::size_t>(ref_tile)];
                        if (land_bound && al_comp >= 0 && rcell.terrain_id != 1) {
                            const int rcomp = land_comp[static_cast<std::size_t>(ref_tile)];
                            if (rcomp >= 0 && rcomp != al_comp) return false;
                        }
                        if (routes != nullptr) {
                            return routes->route(al.tile, ref_tile).turns < 99;
                        }
                        return !(rcell.terrain_id == 1 && land_bound);
                    };
                    if (has_anchor && ref_reachable(cand_sf.anchor_tile)) return true;
                    if (has_target && ref_reachable(cand_sf.target_tile)) return true;
                    return false;
                }
                if (land_bound && al_comp >= 0 && cand_sf.land_component >= 0) {
                    return cand_sf.land_component == al_comp;
                }
                if (cand_sf.anchor_tile >= 0 && cand_sf.anchor_tile < board.grid.tile_count()) {
                    const bool anchor_is_water =
                        board.tiles[static_cast<std::size_t>(cand_sf.anchor_tile)].terrain_id == 1;
                    if (routes != nullptr) {
                        if (routes->route(al.tile, cand_sf.anchor_tile).turns >= 99) {
                            return false;
                        }
                    } else if (anchor_is_water && land_bound) {
                        return false;
                    }
                }
                return true;
            };
            if (!can_support_subfront(k)) {
                if (two_way && can_support_subfront(1 - k)) {
                    k = 1 - k;
                } else {
                    continue;
                }
            }
            auto& sf = res.subfronts[static_cast<std::size_t>(k)];
            sf.allied_strength = sat_add_int(sf.allied_strength, al.strength);
        }

        for (const auto& e : sec_enemies) {
            const bool land_bound = e.tile >= 0 && e.tile < board.grid.tile_count() &&
                                    board.tiles[static_cast<std::size_t>(e.tile)].terrain_id != 1 && !e.transported &&
                                    e.category != ArmyCategory::navy;
            const int e_comp = land_bound ? land_comp[static_cast<std::size_t>(e.tile)] : -1;
            int k = assign_cluster(e.tile, two_way);
            if (two_way && e_comp >= 0) {
                const bool m0 = (res.subfronts[0].land_component == e_comp);
                const bool m1 = (res.subfronts[1].land_component == e_comp);
                if (m0 && !m1) k = 0;
                else if (m1 && !m0) k = 1;
            }
            const auto ks = static_cast<std::size_t>(k);
            auto& sf = res.subfronts[ks];
            if (land_bound && e_comp >= 0 && sf.land_component >= 0 && sf.land_component != e_comp) {
                res.filtered_disconnected_enemy = true;
                continue;
            }
            if (e.directly_visible && sf.anchor_tile >= 0 && sf.anchor_tile < board.grid.tile_count()) {
                if (routes != nullptr && ((land_bound && sf.land_component < 0) || e.transported)) {
                    if (routes->route_threat(e.tile, sf.anchor_tile).turns >= 99) {
                        res.filtered_disconnected_enemy = true;
                        continue;
                    }
                } else if (e.category == ArmyCategory::navy && sea_topo != nullptr &&
                           e.tile >= 0 && e.tile < board.grid.tile_count()) {
                    const auto& ecell = board.tiles[static_cast<std::size_t>(e.tile)];
                    const int e_min_r =
                        ecell.unit ? defs.armies.at(ecell.unit->definition_index).minimum_range : 1;
                    const int e_max_r =
                        ecell.unit ? defs.armies.at(ecell.unit->definition_index).maximum_range : 1;
                    if (sf.land_component < 0) {
                        if (!sea_can_reach_tile(board, *sea_topo, e.tile, sf.anchor_tile) &&
                            !sea_can_reach_within_range(board, *sea_topo, e.tile, sf.anchor_tile, e_min_r, e_max_r)) {
                            res.filtered_disconnected_enemy = true;
                            continue;
                        }
                    } else {
                        if (e_max_r < 1) {
                            res.filtered_disconnected_enemy = true;
                            continue;
                        }
                        auto sea_can_reach = [&](int t) -> bool {
                            return t >= 0 && sea_can_reach_within_range(board, *sea_topo, e.tile, t, e_min_r, e_max_r);
                        };
                        bool navy_can_threaten = sea_can_reach(sf.anchor_tile) || sea_can_reach(sf.target_tile);
                        if (!navy_can_threaten) {
                            for (const auto& c : sec_cities) {
                                if ((!two_way || assign_cluster(c.tile, true) == k) && sea_can_reach(c.tile)) {
                                    navy_can_threaten = true;
                                    break;
                                }
                            }
                        }
                        if (!navy_can_threaten) {
                            for (const auto& u : sec_own_units) {
                                if ((!two_way || assign_cluster(u.tile, true) == k) && sea_can_reach(u.tile)) {
                                    navy_can_threaten = true;
                                    break;
                                }
                            }
                        }
                        if (!navy_can_threaten) {
                            // If this nation operates any naval or embarked force on a sea lane mutually
                            // reachable with this enemy warship, the enemy fleet contests that sea lane
                            // (zero magic thresholds, zero fog leak via own formation_tiles).
                            for (int tid : formation_tiles(board, country)) {
                                if (tid >= 0 && tid < board.grid.tile_count() &&
                                    (sea_can_reach_tile(board, *sea_topo, e.tile, tid) ||
                                     sea_can_reach_tile(board, *sea_topo, tid, e.tile))) {
                                    navy_can_threaten = true;
                                    break;
                                }
                            }
                        }
                        if (!navy_can_threaten) {
                            res.filtered_disconnected_enemy = true;
                            continue;
                        }
                    }
                }
            }
            sf.enemy_strength = sat_add_int(sf.enemy_strength, e.strength);
            if (e.directly_visible) {
                sf.observed_enemy_strength = sat_add_int(sf.observed_enemy_strength, e.strength);
                ++sf.enemy_units;
                vis_foe_tiles[ks].push_back(e.tile);
                if (e.identity != 0) res.visible_enemy_ids[ks].emplace_back(e.identity, e.strength);
                add_unit_to_arms(sf.observed_enemy_arms, obs_foe_hp[ks], obs_foe_mhp[ks], e.category, e.strength,
                                 e.max_strength, OrdnanceId::none);
            } else {
                con_foe_tiles[ks].push_back(e.tile);
            }
            add_unit_to_arms(sf.enemy_arms, foe_hp[ks], foe_mhp[ks], e.category, e.strength, e.max_strength,
                             OrdnanceId::none);
            if (e.strength > strong_foe_hp[ks]) {
                strong_foe_hp[ks] = e.strength;
                strong_foe_tile[ks] = e.tile;
            }
        }

        for (int k = 0; k < count; ++k) {
            const auto ks = static_cast<std::size_t>(k);
            auto& sf = res.subfronts[ks];
            finalize_arms_health(sf.own_arms, own_hp[ks], own_mhp[ks]);
            finalize_arms_health(sf.enemy_arms, foe_hp[ks], foe_mhp[ks]);
            finalize_arms_health(sf.observed_enemy_arms, obs_foe_hp[ks], obs_foe_mhp[ks]);
            sf.observed_enemy_hp_sum = obs_foe_hp[ks];
            sf.observed_enemy_max_hp_sum = obs_foe_mhp[ks];
            if (sf.own_units > 0) {
                sf.supply_health = std::max(10, 100 - (res.isolated_units[ks] * 80) / sf.own_units);
            }

            const bool sf_endangered =
                sf.best_defend_city >= 0 && max_city_threat[ks] > 0 &&
                (static_cast<std::int64_t>(max_city_threat[ks]) * 2 >=
                     std::max<std::int64_t>(1, static_cast<std::int64_t>(sf.own_strength) + sf.allied_strength / 3) ||
                 (board.tiles[static_cast<std::size_t>(sf.best_defend_city)].construction &&
                  (board.tiles[static_cast<std::size_t>(sf.best_defend_city)].construction->capital_id >= 0 ||
                   board.tiles[static_cast<std::size_t>(sf.best_defend_city)].objective == 1) &&
                  static_cast<std::int64_t>(max_city_threat[ks]) * 3 >= std::max<std::int64_t>(1, sf.own_strength)));

            if (sector_in.has_interrupted_link && sf.own_units > 0 &&
                (!two_way || assign_cluster(sector_in.interrupted_link_tile, true) == k)) {
                sf.suggested_mission = FrontMission::restore_supply;
            } else if (sf_endangered || (sf.own_units == 0 && sf.best_defend_city >= 0)) {
                sf.suggested_mission = FrontMission::defend;
            } else if (sector_in.national_shortage && sf.target_tile < 0 && sf.best_defend_city >= 0) {
                sf.suggested_mission = FrontMission::regroup;
            } else if (sf.target_tile >= 0) {
                sf.suggested_mission = FrontMission::advance;
            } else {
                sf.suggested_mission = FrontMission::defend;
            }

            int urg = 0;
            if (sf.own_units > 0 || sf.enemy_strength > 0 || sf.key_city_tile >= 0) {
                urg += static_cast<int>(
                    std::clamp<std::int64_t>(static_cast<std::int64_t>(sf.enemy_strength) / 8, 0, 90));
                if (sf_endangered) urg += 65 + best_def_val[ks] / 2;
                if (sf.suggested_mission == FrontMission::advance) urg += sf.attack_target_value / 2;
                if (sf.suggested_mission == FrontMission::restore_supply) urg += 35;
                if (sf.own_units > sf.enemy_units) urg += 15;
            }
            sf.urgency = urg;

            const int own_ref = strong_own_tile[ks] >= 0 ? strong_own_tile[ks] : sf.anchor_tile;
            const int foe_ref = strong_foe_tile[ks] >= 0 ? strong_foe_tile[ks] : sf.target_tile;
            compute_subfront_terrain_geometry(board, defs, country, visible, land_comp, sec_cities, vis_foe_tiles[ks],
                                              con_foe_tiles[ks], own_ref, foe_ref, count, res.isolated_units[ks], sf);
        }
        return res;
    };

    if (candidate_split) {
        auto cand = build_subfronts_for_mode(true);
        auto non_trivial = [](const AbstractSubFront& sf) {
            const bool friendly_stake = (sf.own_units > 0 && sf.own_strength >= 40) || sf.key_city_tile >= 0;
            const bool activity = sf.enemy_strength > 0 || sf.target_tile >= 0 || sf.own_strength >= 80;
            return friendly_stake && activity;
        };
        const bool any_conflict = (cand.subfronts[0].enemy_strength > 0 || cand.subfronts[1].enemy_strength > 0 ||
                                   cand.subfronts[0].target_tile >= 0 || cand.subfronts[1].target_tile >= 0);
        const bool sep_ok =
            (forced_comp0 >= 0 && forced_comp1 >= 0) ||
            (cand.subfronts[0].anchor_tile >= 0 && cand.subfronts[1].anchor_tile >= 0 &&
             board.grid.distance(cand.subfronts[0].anchor_tile, cand.subfronts[1].anchor_tile) > 8);
        if (non_trivial(cand.subfronts[0]) && non_trivial(cand.subfronts[1]) && any_conflict && sep_ok) {
            cand.primary_subfront = (cand.subfronts[1].urgency > cand.subfronts[0].urgency) ? 1 : 0;
            return cand;
        }
    }

    out = build_subfronts_for_mode(false);
    out.subfront_count = 1;
    out.primary_subfront = 0;
    return out;
}

} // namespace ew4::rules
