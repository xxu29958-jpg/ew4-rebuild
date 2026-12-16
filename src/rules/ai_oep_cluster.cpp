#include "rules/ai_oep_internal.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/territory.hpp"
#include "rules/ai_garrison.hpp"
#include "rules/ai_influence.hpp"
#include "rules/attack_action.hpp"
#include "rules/attack_targets.hpp"
#include "rules/city_simulation.hpp"
#include "rules/commander_synergy.hpp"
#include "rules/damage_formula.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/movement.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/theater_surge_entry.hpp"
#include "rules/unit_turn.hpp"
#include "rules/supply_travel.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace ew4::rules::oep_detail {

namespace {
void prepare_passage(const CombatSnapshot& board, ClusterContext& ctx) {
    auto& st = ctx.initial_state;
    auto& access = ctx.passage;
    access.theater_diplomacy = uses_theater_diplomacy(board);
    std::array<int, 2 * kMaxClusterTiles + 2> countries{};
    int count = 0;
    auto local_key = [&](int country) {
        for (int k = 1; k <= count; ++k)
            if (countries[k] == country) return static_cast<std::uint8_t>(k);
        countries[++count] = country;
        return static_cast<std::uint8_t>(count);
    };
    local_key(ctx.country);
    for (int i = 0; i < st.tile_count; ++i) {
        auto& tile = st.tiles[i];
        const auto& cell = board.tiles[tile.world_tile];
        // Open-sea flags can identify unseen fleets. Only land and ports have a host.
        if ((cell.terrain_id != 1 || cell.construction) && cell.country) tile.host = local_key(*cell.country);
        // As in movement_entry_cost, a group-only game uses the tile owner
        // for transit. Only theater diplomacy distinguishes a visiting force.
        if (tile.occupant_side) {
            const auto occupant = access.theater_diplomacy ? cell.force_country() : cell.country;
            if (occupant) tile.force = local_key(*occupant);
        }
    }
    for (int actor = 0; actor <= st.enemy_count; ++actor) {
        const int key = actor ? st.tiles[st.enemies[actor - 1].tile_idx].force : 1;
        const int mover = countries[key];
        const auto bit = static_cast<std::uint16_t>(1u << actor);
        if (key) access.rights[key].actors |= bit;
        for (int k = 1; k <= count; ++k) {
            auto& rights = access.rights[k];
            if (countries_can_pass(board, mover, countries[k])) rights.transit |= bit;
            if (countries_hostile(board, mover, countries[k])) rights.hostile |= bit;
            if (countries_allied(board, mover, countries[k])) rights.allied |= bit;
        }
    }
}
} // namespace

void apply_commander_style(ClusterContext& ctx, const CommanderSnapshot& commander) {
    const auto traits = resolve_commander_traits(*ctx.defs, commander);
    const float risk = std::clamp<int>(traits.risk_appetite, -2, 2) * 0.18f;
    const float caution = std::clamp<int>(traits.retreat_threshold, -2, 2) * 0.10f;
    const float concentration = std::clamp<int>(traits.concentration_bias, -2, 2) * 0.12f;
    const float experience = commander_experience_stability(commander) / 100.0f;
    const int cavalry = std::clamp(commander.abilities[1], 0, 8);
    const int artillery = std::clamp(commander.abilities[2], 0, 8);
    ctx.w_off *= 1.0f + risk - caution;
    ctx.w_def *= 1.0f - risk + caution + experience;
    ctx.w_siege *= 1.0f + concentration + (artillery - cavalry) * 0.055f;
    ctx.w_flank *= 1.0f + risk * 0.5f + (cavalry - artillery) * 0.055f;
}

bool build_cluster_context(const CombatSnapshot& position,
                           const CombatDefinitions& definitions,
                           int country,
                           AiSearchBounds bounds,
                           const FrontOrder* order,
                           std::span<const std::uint8_t> vis,
                           const BoardTacticalScan& scan,
                           const std::vector<UnitTierClassification>& tiers,
                           int anchor_tile,
                           bool asymmetric_disabled,
                           const OepClusterConfig& config,
                           ClusterContext& ctx) {
    // A prior attempt can return partway through construction. Reset
    // every derived value, including the old world-to-local index, before
    // reusing that output. The normal fresh context needs no second reset.
    if (ctx.board) ctx = ClusterContext{};
    const bool candidate = CandidateDecision::active(country);
    ctx.board = &position;
    ctx.defs = &definitions;
    ctx.grid = position.grid;
    ctx.country = country;
    ctx.directive_target = order && order->target >= 0 && order->target < position.grid.tile_count() ? order->target : -1;
    ctx.directive_mission = order ? order->mission : FrontMission::advance;
    ctx.dynamic_battlefield = position.dynamic_battlefield;
    ctx.city_industry = position.city_industry;
    ctx.theater_rollout = candidate && position.city_industry;
    const auto it_mv = definitions.terrain_movement.find(0);
    ctx.inf_move_cost = it_mv != definitions.terrain_movement.end() &&
                        (it_mv->second > 0 || (ctx.theater_rollout && it_mv->second == 0)) ? it_mv->second : 2;
    ctx.has_free_land = false;
    ctx.doctrine = resolve_doctrine_profile(definitions, position.countries.at(country), country);
    ctx.w_off = static_cast<float>(ctx.doctrine.offense_tempo) / 100.0f;
    ctx.w_def = static_cast<float>(ctx.doctrine.depth_defense) / 100.0f;
    ctx.w_siege = static_cast<float>(ctx.doctrine.siege_concentration) / 100.0f;
    ctx.w_flank = static_cast<float>(ctx.doctrine.flank_maneuver) / 100.0f;
    ctx.w_amph = static_cast<float>(ctx.doctrine.amphibious_projection) / 100.0f;
    const TheaterDirective* directive = nullptr;
    if (position.city_industry && ctx.directive_target >= 0) {
        const auto& directives = position.countries.at(country).theater_directives;
        const auto it = directives.find(order->sector);
        if (it != directives.end() && it->second.target == order->target && it->second.mission == order->mission) {
            directive = &it->second;
        }
        ctx.mission_weight = 1.0f;
        const auto& target = position.tiles[static_cast<std::size_t>(order->target)];
        const bool known_owner = target.terrain_id != 1 || target.construction ||
                                 is_tile_directly_visible(position, vis, order->target);
        const bool friendly = known_owner && target.country && countries_allied(position, country, *target.country);
        if (order->mission == FrontMission::advance && friendly) ctx.mission_weight = 0.0f;
        if (order->mission == FrontMission::regroup) {
            if (friendly) ctx.rally_tile = order->target;
            else {
                for (const auto& site : scan.own_sites) {
                    if (!site.threatened() && (ctx.rally_tile < 0 || ctx.grid.distance(anchor_tile, site.tile) <
                                                                 ctx.grid.distance(anchor_tile, ctx.rally_tile))) {
                        ctx.rally_tile = site.tile;
                    }
                }
            }
        }
        if (preserving_force(ctx)) {
            ctx.w_def *= order->mission == FrontMission::regroup ? 1.7f : 1.35f;
            if (order->mission == FrontMission::regroup) ctx.w_off *= 0.75f;
        }
    }

    // Precompute flat defense lookup tables.
    for (const auto& [tt, dp] : definitions.terrain_penalties) {
        if (tt >= 0 && tt < 16) ctx.terrain_pen_table[static_cast<std::size_t>(tt)] = dp;
    }
    for (const auto& [inst, dp] : definitions.installation_penalties) {
        if (inst >= 0 && inst < 8) ctx.inst_pen_table[static_cast<std::size_t>(inst)] = dp;
    }
    for (const auto& [ct, vec] : definitions.construction_avoid) {
        if (ct >= 0 && ct < 8) {
            for (std::size_t lv = 0; lv < std::min<std::size_t>(vec.size(), 8); ++lv) {
                ctx.construction_avoid_table[static_cast<std::size_t>(ct)][lv] = static_cast<std::int16_t>(vec[lv]);
            }
        }
    }

    // Resolve territory rank for baseline pop[0] ordering without allocating a formation_tiles vector.
    const auto& terr_order = position.countries.at(country).territory_order;
    auto territory_rank_of = [&](int w_tile) -> int {
        const auto it = std::find(terr_order.begin(), terr_order.end(), w_tile);
        if (it != terr_order.end()) return static_cast<int>(it - terr_order.begin());
        return static_cast<int>(terr_order.size()) + w_tile;
    };

    // 1. Select coupled friendly cluster units (up to max_cluster_units <= 8), anchor first.
    const int anchor_cls_idx = [&]() {
        for (int i = 0; i < static_cast<int>(tiers.size()); ++i) {
            if (tiers[static_cast<std::size_t>(i)].tile == anchor_tile) return i;
        }
        return -1;
    }();
    if (anchor_cls_idx < 0) return false;

    std::vector<int> selected_cls{anchor_cls_idx};
    const int max_f = std::clamp(config.max_cluster_units, 1, kMaxClusterFriendly);

    // Resolve the assignment now, but let ordinary coupling establish actor
    // order first. The local search seed and action indices depend on it.
    std::optional<SurgeIntent> sector_surge;
    std::optional<SurgeIntent> active_surge;
    auto is_surge_role_id = [](const SurgeIntent& s, std::uint64_t id) {
        return id != 0 && (id == s.vanguard || id == s.reserve || (s.prep && id == s.prep));
    };
    auto pull_surge_roles = [&](const SurgeIntent& s) {
        for (std::uint64_t rid : {s.vanguard, s.reserve, s.prep}) {
            if (!rid) continue;
            int found_i = -1;
            for (int i = 0; i < static_cast<int>(tiers.size()); ++i) {
                const auto& u = position.tiles[static_cast<std::size_t>(tiers[static_cast<std::size_t>(i)].tile)].unit;
                if (u && u->identity == rid) { found_i = i; break; }
            }
            if (found_i < 0 || std::find(selected_cls.begin(), selected_cls.end(), found_i) != selected_cls.end()) continue;
            if (static_cast<int>(selected_cls.size()) < max_f) {
                selected_cls.push_back(found_i);
            } else {
                // Evict the last non-anchor, non-surge peer so a bound surge role never acts without its triad.
                for (int k = static_cast<int>(selected_cls.size()) - 1; k >= 1; --k) {
                    const auto& eu = position.tiles[static_cast<std::size_t>(tiers[static_cast<std::size_t>(selected_cls[static_cast<std::size_t>(k)])].tile)].unit;
                    if (!eu || !is_surge_role_id(s, eu->identity)) {
                        selected_cls[static_cast<std::size_t>(k)] = found_i;
                        break;
                    }
                }
            }
        }
    };
    if (order && order->reviewed_round > 0 && definitions.ai_ablation.operator_trial.surge(country) &&
        position.countries.at(country).front.reserve_unit != 0) {
        if (auto binding = selected_surge({position, definitions, country, order->reviewed_round, vis});
            binding && binding->sector == order->sector && binding->target == order->target) {
            sector_surge = binding;
            const auto& anchor_u = position.tiles[static_cast<std::size_t>(anchor_tile)].unit;
            const bool anchor_in_surge = anchor_u && is_surge_role_id(*binding, anchor_u->identity);
            if (anchor_in_surge || position.grid.distance(anchor_tile, binding->target) <= 4) {
                active_surge = binding;
            }
        }
    }

    // Iteratively pull in coupled Pivotal/Active units (or nearby units when A3N is disabled).
    std::vector<int> candidate_indices;
    for (int i = 0; i < static_cast<int>(tiers.size()); ++i) {
        if (i == anchor_cls_idx) continue;
        const auto& c = tiers[static_cast<std::size_t>(i)];
        if (!asymmetric_disabled && c.tier == UnitAbstractionTier::routine) continue;
        candidate_indices.push_back(i);
    }
    std::sort(candidate_indices.begin(), candidate_indices.end(), [&](int a, int b) {
        const auto& ca = tiers[static_cast<std::size_t>(a)];
        const auto& cb = tiers[static_cast<std::size_t>(b)];
        if (ca.amphibious_coupled != cb.amphibious_coupled) return ca.amphibious_coupled > cb.amphibious_coupled;
        if (ca.tier != cb.tier) return ca.tier > cb.tier;
        if (ca.criticality != cb.criticality) return ca.criticality > cb.criticality;
        const int da = position.grid.distance(anchor_tile, ca.tile);
        const int db = position.grid.distance(anchor_tile, cb.tile);
        if (da != db) return da < db;
        return ca.tile < cb.tile;
    });

    auto expand_coupled = [&]() {
        int pivotal_in_cluster = 0;
        for (int si : selected_cls) {
            if (tiers[static_cast<std::size_t>(si)].tier == UnitAbstractionTier::pivotal) ++pivotal_in_cluster;
        }
        bool progress = true;
        while (progress && static_cast<int>(selected_cls.size()) < max_f) {
            progress = false;
            for (int ci : candidate_indices) {
                if (static_cast<int>(selected_cls.size()) >= max_f) break;
                if (std::find(selected_cls.begin(), selected_cls.end(), ci) != selected_cls.end()) continue;
                const auto& cand = tiers[static_cast<std::size_t>(ci)];
                if (!asymmetric_disabled && cand.tier == UnitAbstractionTier::pivotal &&
                    pivotal_in_cluster >= config.max_pivotal_per_cluster) {
                    continue;
                }
                bool coupled = false;
                for (int si : selected_cls) {
                    const auto& existing = tiers[static_cast<std::size_t>(si)];
                    const int d = position.grid.distance(cand.tile, existing.tile);
                    if (d <= 4) {
                        coupled = true;
                        break;
                    }
                    if (cand.amphibious_coupled && existing.amphibious_coupled && d <= 6) {
                        coupled = true;
                        break;
                    }
                    // Shared visible enemy within firing/assault reach of both units.
                    if (d <= 6) {
                        for (const auto& foe : scan.visible_enemies) {
                            if (position.grid.distance(cand.tile, foe.tile) <= 4 &&
                                position.grid.distance(existing.tile, foe.tile) <= 4) {
                                coupled = true;
                                break;
                            }
                        }
                        if (coupled) break;
                    }
                }
                if (coupled) {
                    if (position.city_industry) {
                        const auto& peer = *position.tiles[static_cast<std::size_t>(cand.tile)].unit;
                        const auto peer_order = directive_front_order(position, definitions, country, peer);
                        if (peer_order && (!order || peer_order->mission != order->mission ||
                            peer_order->target != order->target || peer_order->sector != order->sector)) continue;
                    }
                    selected_cls.push_back(ci);
                    if (cand.tier == UnitAbstractionTier::pivotal) ++pivotal_in_cluster;
                    progress = true;
                }
            }
        }
    };
    expand_coupled();
    // A peripheral anchor may have reached a bound role during expansion.
    if (sector_surge && !active_surge) {
        for (int si : selected_cls) {
            const auto& su = position.tiles[static_cast<std::size_t>(tiers[static_cast<std::size_t>(si)].tile)].unit;
            if (su && is_surge_role_id(*sector_surge, su->identity)) {
                active_surge = sector_surge;
                break;
            }
        }
    }
    if (active_surge) {
        const auto count = selected_cls.size();
        pull_surge_roles(*active_surge);
        // A routine role can be the only link to a distant peer. Only new
        // members with space left can open any further coupling.
        if (selected_cls.size() > count && static_cast<int>(selected_cls.size()) < max_f) expand_coupled();
    }

    // 2. Select known directly-visible hostile enemies near the cluster (<= 12).
    const int max_e = std::clamp(config.max_cluster_enemies, 1, kMaxClusterEnemy);
    std::vector<std::pair<int, int>> enemy_ranked; // (priority, scan_index)
    for (int ei = 0; ei < static_cast<int>(scan.visible_enemies.size()); ++ei) {
        const auto& foe = scan.visible_enemies[static_cast<std::size_t>(ei)];
        int min_d = 99;
        for (int si : selected_cls) {
            min_d = std::min(min_d, position.grid.distance(tiers[static_cast<std::size_t>(si)].tile, foe.tile));
        }
        if (min_d <= 5 || (active_surge && foe.tile == active_surge->target)) {
            int prio = (6 - std::min(min_d, 6)) * 30 + (foe.on_site ? 45 : 0) + (foe.is_objective ? 40 : 0) +
                       (foe.has_commander ? 20 : 0);
            if (ctx.mission_weight > 0 && foe.tile == ctx.directive_target) prio += 120;
            if (active_surge && foe.tile == active_surge->target) prio += 300;
            enemy_ranked.emplace_back(prio, ei);
        }
    }
    std::sort(enemy_ranked.begin(), enemy_ranked.end(), [&](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first > b.first;
        return scan.visible_enemies[static_cast<std::size_t>(a.second)].tile <
               scan.visible_enemies[static_cast<std::size_t>(b.second)].tile;
    });
    if (static_cast<int>(enemy_ranked.size()) > max_e) {
        enemy_ranked.resize(static_cast<std::size_t>(max_e));
    }

    // Check if there is any nearby hostile city/objective within reach even if enemies list is empty.
    bool has_near_hostile_site = false;
    for (const auto& hs : scan.hostile_sites) {
        for (int si : selected_cls) {
            if (position.grid.distance(tiers[static_cast<std::size_t>(si)].tile, hs.tile) <= 4) {
                has_near_hostile_site = true;
                break;
            }
        }
        if (has_near_hostile_site) break;
    }

    // When A3N is enabled and there are NO visible enemies AND NO nearby hostile cities/objectives,
    // no local multi-unit combat optimization is needed (return false -> fast fallback to strategic march).
    const bool near_cut = ctx.mission_weight > 0 && ctx.directive_mission == FrontMission::restore_supply &&
                          position.grid.distance(anchor_tile, ctx.directive_target) <= 4;
    if (!asymmetric_disabled && enemy_ranked.empty() && !has_near_hostile_site && !near_cut) {
        return false;
    }

    // 3. Collect active cluster tiles (<= 96) with strict priority:
    //    (a) friendly & enemy unit tiles, (b) hostile cities near cluster,
    //    (c) reachable tiles of friendly units, (d) approach corridors between enemies & friendlies (for Ply-2!),
    //    (e) immediate 6 neighbors of units & landings.
    auto& st = ctx.initial_state;
    st = LocalClusterState{};

    const int goal = ctx.mission_weight > 0 && ctx.directive_mission == FrontMission::regroup
        ? ctx.rally_tile : ctx.directive_target;
    auto add_sim_tile = [&](int world_tile) -> std::int8_t {
        if (!tile_in_bounds(position.grid, bounds, world_tile)) return -1;
        const auto& cell = position.tiles[static_cast<std::size_t>(world_tile)];
        if (!cell.active) return -1;
        if (const std::int8_t existing = ctx.tile_map.find(world_tile); existing >= 0) return existing;
        if (st.tile_count >= kMaxClusterTiles) return -1;

        const std::int8_t idx = static_cast<std::int8_t>(st.tile_count++);
        ctx.tile_map.insert(world_tile, idx);
        auto& t = st.tiles[static_cast<std::size_t>(idx)];
        t.world_tile = world_tile;
        ctx.order_distance[static_cast<std::size_t>(idx)] = goal >= 0 ? position.grid.distance(world_tile, goal) : -1;
        t.terrain_id = static_cast<std::int8_t>(std::clamp(cell.terrain_id, 0, 127));
        t.vegetation = static_cast<std::int8_t>(std::clamp(cell.vegetation, 0, 127));
        if (const auto tit = definitions.terrain_type_by_id.find(cell.terrain_id);
            tit != definitions.terrain_type_by_id.end()) {
            t.terrain_type = static_cast<std::int8_t>(std::clamp(tit->second, 0, 15));
        }
        const bool directly_vis = is_tile_directly_visible(position, vis, world_tile);
        ctx.observed[idx] = directly_vis;
        // Strictly fog-safe: never read `cell.country` on an unobserved open-sea tile without a port (hidden ship marker).
        if ((directly_vis || cell.terrain_id != 1 || cell.construction) && cell.country) {
            if (*cell.country == country) t.owner_side = 1;
            else if (countries_hostile(position, country, *cell.country)) t.owner_side = 2;
            else if (countries_allied(position, country, *cell.country)) t.owner_side = 3;
        }
        if (cell.construction) {
            t.construction_type = static_cast<std::int8_t>(std::clamp(cell.construction->type, -1, 7));
            t.construction_level = static_cast<std::int8_t>(std::clamp(cell.construction->level, 0, 8));
            // Strictly fog-safe: unseen enemy construction durability defaults to 100!
            const int dur = (directly_vis || t.owner_side == 1 || t.owner_side == 3)
                ? cell.construction->durability : 100;
            t.construction_durability = static_cast<std::int8_t>(std::clamp(dur, 0, 100));
            t.is_capital = (cell.construction->capital_id >= 0);
        }
        // Strictly fog-safe: only read installation & fire on directly visible or friendly/allied tiles!
        if (directly_vis || t.owner_side == 1 || t.owner_side == 3) {
            if (cell.installation) {
                t.installation = static_cast<std::int8_t>(std::clamp(*cell.installation, -1, 7));
                t.installation_durability = static_cast<std::int8_t>(std::clamp(cell.installation_durability, 0, 100));
            }
            t.fire = static_cast<std::int8_t>(std::clamp(cell.fire, 0, 10));
        }
        t.objective = static_cast<std::int8_t>(std::clamp(cell.objective, 0, 2));
        t.city_value = static_cast<std::int16_t>(std::clamp(site_strategic_value(cell), 0, 1000));
        t.is_coastal = (t.city_value > 0) && (cell.terrain_id == 1 || has_adjacent_sea(position, world_tile));
        if (cell.construction) {
            CombatTileSnapshot observed{};
            observed.construction = cell.construction;
            t.transfer_disrupts = ctx.theater_rollout && transfer_disrupts_industry(position.city_industry, cell);
            if (candidate) observed.construction->durability = t.construction_durability;
            // Facility condition is an observation. Passage depends on the simulated host.
            observed.industry_disrupted = candidate && directly_vis && cell.industry_disrupted;
            t.supply_value = static_cast<std::int16_t>(std::clamp(station_supply(position, observed, definitions), 0, 300));
        }
        t.choke_val = (ctx.dynamic_battlefield && cell.terrain_id != 1)
            ? static_cast<std::int16_t>(chokepoint_value(position, definitions, world_tile))
            : std::int16_t{0};
        const int terrain_cost = ctx.theater_rollout ? cell.movement_cost : std::clamp(cell.movement_cost, 1, 16);
        ctx.terrain_costs[static_cast<std::size_t>(idx)] = terrain_cost;
        if (cell.terrain_id != 1 && terrain_cost == 0) ctx.has_free_land = true;
        t.river_edges = cell.river_edges;
        t.bridge_edges = static_cast<std::uint8_t>(cell.bridge_edges[0] | cell.bridge_edges[1] | cell.bridge_edges[2]);
        t.sea_blocked_edges = cell.sea_blocked_edges;
        for (const auto& own_s : scan.own_sites) {
            if (own_s.tile == world_tile && own_s.threatened()) {
                t.initial_site_threat = ctx.theater_rollout ? own_s.threat : SiteThreat::possible_entry;
                break;
            }
        }
        return idx;
    };

    // Priority (a): friendly cluster units & enemy cluster units.
    for (int ci : selected_cls) {
        (void)add_sim_tile(tiers[static_cast<std::size_t>(ci)].tile);
    }
    for (const auto& [prio, ei] : enemy_ranked) {
        (void)prio;
        (void)add_sim_tile(scan.visible_enemies[static_cast<std::size_t>(ei)].tile);
    }
    // The eventual lead can be far from the anchor. Reuse each selected
    // unit's actual visible destinations for the order and its portfolio.
    std::array<MovementSearch, kMaxClusterFriendly> reach_cache{};
    for (std::size_t si = 0; si < selected_cls.size(); ++si) {
        const auto& cls = tiers[static_cast<std::size_t>(selected_cls[si])];
        if (cls.can_move)
            reach_cache[si] = query_movement(position, definitions, cls.tile,
                {country, true, -1, vis, MovementVisibilityMode::restrict_to_visible});
    }
    const auto reachable_order = [&] {
        if (!ctx.theater_rollout || ctx.directive_mission == FrontMission::regroup ||
            !is_tile_directly_visible(position, vis, ctx.directive_target)) return false;
        for (std::size_t si = 0; si < selected_cls.size(); ++si) {
            const auto& destinations = reach_cache[si].destinations;
            if (std::find(destinations.begin(), destinations.end(), ctx.directive_target) != destinations.end())
                return true;
        }
        return false;
    };
    // Priority (b): nearby hostile cities/ports/objectives & threatened own cities (plus active surge tiles).
    if (active_surge) {
        ctx.objective_idx = add_sim_tile(active_surge->target);
        if (active_surge->approach >= 0) (void)add_sim_tile(active_surge->approach);
        for (int nb : position.grid.neighbors(active_surge->target)) {
            if (nb >= 0 && is_tile_directly_visible(position, vis, nb)) (void)add_sim_tile(nb);
        }
    } else if (ctx.mission_weight > 0 &&
               (position.grid.distance(anchor_tile, ctx.directive_target) <= 6 || reachable_order())) {
        ctx.objective_idx = add_sim_tile(ctx.directive_target);
    }
    for (const auto& hs : scan.hostile_sites) {
        if (position.grid.distance(anchor_tile, hs.tile) <= 5) (void)add_sim_tile(hs.tile);
    }
    for (const auto& os : scan.own_sites) {
        if (os.threatened() && position.grid.distance(anchor_tile, os.tile) <= 4) (void)add_sim_tile(os.tile);
    }
    // Priority (c): 6 neighbors of all friendly & enemy cluster units.
    for (int ci : selected_cls) {
        for (int nb : position.grid.neighbors(tiers[static_cast<std::size_t>(ci)].tile)) {
            if (nb >= 0) (void)add_sim_tile(nb);
        }
    }
    for (const auto& [prio, ei] : enemy_ranked) {
        (void)prio;
        for (int nb : position.grid.neighbors(scan.visible_enemies[static_cast<std::size_t>(ei)].tile)) {
            if (nb >= 0) (void)add_sim_tile(nb);
        }
    }
    // Priority (d): Approach corridors between enemies and friendlies within threat reach (crucial for Ply-2 cavalry!).
    for (const auto& [prio, ei] : enemy_ranked) {
        (void)prio;
        const auto& foe = scan.visible_enemies[static_cast<std::size_t>(ei)];
        const int ew = foe.tile;
        const int max_d = (foe.category == ArmyCategory::cavalry || foe.move_radius >= 3) ? 4 : 3;
        for (int ci : selected_cls) {
            if (st.tile_count >= kMaxClusterTiles - 12) break;
            const int fw = tiers[static_cast<std::size_t>(ci)].tile;
            const int d_ef = position.grid.distance(ew, fw);
            if (d_ef < 2 || d_ef > max_d) continue;
            for (int n1 : position.grid.neighbors(ew)) {
                if (n1 < 0) continue;
                if (position.grid.distance(n1, fw) < d_ef) {
                    (void)add_sim_tile(n1);
                    if (d_ef >= 3) {
                        for (int n2 : position.grid.neighbors(n1)) {
                            if (n2 >= 0 && position.grid.distance(n2, fw) < d_ef &&
                                position.grid.distance(n2, ew) <= 2) {
                                (void)add_sim_tile(n2);
                            }
                        }
                    }
                }
            }
        }
    }
    // Priority (e): Friendly unit movement destinations (cached & reused directly in build_unit_portfolio!).
    for (std::size_t si = 0; si < selected_cls.size(); ++si) {
        for (int dst : reach_cache[si].destinations) {
            (void)add_sim_tile(dst);
            if (st.tile_count >= kMaxClusterTiles - 6) break;
        }
    }
    // Priority (f): Neighbors of already-added landing tiles (for envelopment/surrounding checks).
    const int base_count = st.tile_count;
    for (int i = 0; i < base_count && st.tile_count < kMaxClusterTiles; ++i) {
        for (int nb : position.grid.neighbors(st.tiles[static_cast<std::size_t>(i)].world_tile)) {
            if (nb >= 0 && st.tile_count < kMaxClusterTiles) (void)add_sim_tile(nb);
        }
    }

    // Populate friendly units into LocalClusterState.
    st.friendly_count = 0;
    for (int ci : selected_cls) {
        const auto& cls = tiers[static_cast<std::size_t>(ci)];
        const std::int8_t li = ctx.tile_map.find(cls.tile);
        if (li < 0) continue;
        const int slot = st.friendly_count++;
        const auto& u = *position.tiles[static_cast<std::size_t>(cls.tile)].unit;
        if (directive && ctx.mission_weight > 0 &&
            has_tactical_reserve_assignment(position, definitions, country, cls.tile, directive)) {
            ctx.mission_weight = std::min(1.8f, ctx.mission_weight + 0.4f);
        }
        st.friendlies[static_cast<std::size_t>(slot)] =
            make_sim_unit(position, definitions, cls.tile, li, u, country, true, cls.is_garrison_reserved,
                          ctx.theater_rollout);
        const auto category = st.friendlies[static_cast<std::size_t>(slot)].category;
        if (category != ArmyCategory::navy && category != ArmyCategory::fort && cls.can_move) ctx.has_assault_corps = true;
        st.tiles[static_cast<std::size_t>(li)].occupant_side = 1;
        st.tiles[static_cast<std::size_t>(li)].occupant_slot = static_cast<std::int8_t>(slot);
        ctx.friendly_world_tiles[static_cast<std::size_t>(slot)] = cls.tile;
        ctx.friendly_territory_rank[static_cast<std::size_t>(slot)] = territory_rank_of(cls.tile);
        ctx.friendly_tiers[static_cast<std::size_t>(slot)] =
            asymmetric_disabled ? UnitAbstractionTier::pivotal : cls.tier;
        ctx.friendly_can_move[static_cast<std::size_t>(slot)] = cls.can_move;
        ctx.friendly_can_attack[static_cast<std::size_t>(slot)] = cls.can_attack;
        ctx.friendly_can_wait[static_cast<std::size_t>(slot)] =
            (u.behavior == 0 || u.behavior == 2 || u.behavior == 3);
        ctx.friendly_amphibious[static_cast<std::size_t>(slot)] = cls.amphibious_coupled;
    }
    if (st.friendly_count == 0) return false;

    // Populate known visible enemy units into LocalClusterState.
    st.enemy_count = 0;
    for (const auto& [prio, ei] : enemy_ranked) {
        (void)prio;
        const int ew = scan.visible_enemies[static_cast<std::size_t>(ei)].tile;
        const std::int8_t li = ctx.tile_map.find(ew);
        if (li < 0) continue;
        const auto& cell = position.tiles[static_cast<std::size_t>(ew)];
        if (!cell.unit || !cell.force_country()) continue;
        const int slot = st.enemy_count++;
        if (ctx.theater_rollout && ctx.observed[li])
            ctx.screen_range[slot] = supply::screen_range(cell, definitions);
        // The battle cursor advances through contiguous country ordinals.
        // Skipped seats do not change the order of the remaining actors.
        const int mover = *cell.force_country();
        const int offset = mover - country;
        ctx.enemy_turn[slot] = ctx.theater_rollout
            ? (offset > 0 ? offset : offset + static_cast<int>(position.countries.size())) : 0;
        st.enemies[static_cast<std::size_t>(slot)] =
            make_sim_unit(position, definitions, ew, li, *cell.unit, mover, false, false, ctx.theater_rollout);
        st.tiles[static_cast<std::size_t>(li)].occupant_side = 2;
        st.tiles[static_cast<std::size_t>(li)].occupant_slot = static_cast<std::int8_t>(slot);
    }

    // Populate static ally anchors inside cluster tiles (spent own units, uncommanded player_sector units, allied units).
    st.static_ally_count = 0;
    st.spent_friendly_count = 0;
    for (int i = 0; i < st.tile_count; ++i) {
        auto& t = st.tiles[static_cast<std::size_t>(i)];
        if (t.occupant_side != 0) continue;
        if (!is_tile_directly_visible(position, vis, t.world_tile)) continue;
        const auto& cell = position.tiles[static_cast<std::size_t>(t.world_tile)];
        if (!cell.unit || !cell.force_country()) continue;
        const int fc = *cell.force_country();
        if (fc == country || countries_allied(position, country, fc)) {
            const auto& u = *cell.unit;
            if (st.static_ally_count < kMaxClusterStaticAllies) {
                const int slot = st.static_ally_count++;
                st.static_allies[static_cast<std::size_t>(slot)] = {
                    static_cast<std::int8_t>(i),
                    definitions.armies.at(u.definition_index).category
                };
                t.occupant_side = 3;
                t.occupant_slot = static_cast<std::int8_t>(slot);
            }
            // Own already-spent commanded units near the cluster refresh on Turn 2 (Ply-3 continuation)!
            if (fc == country && commands_unit(position, country, t.world_tile) &&
                st.spent_friendly_count < kMaxClusterSpentFriendly && u.strength > 0) {
                st.spent_friendlies[static_cast<std::size_t>(st.spent_friendly_count++)] =
                    make_sim_unit(position, definitions, t.world_tile, static_cast<std::int8_t>(i), u, country,
                                  true, false, ctx.theater_rollout);
            }
        } else if (definitions.ai_ablation.operator_trial.static_foes(country) &&
                   countries_hostile(position, country, fc)) {
            t.occupant_side = SimTile::static_foe;
        }
        // The actor limits bound replies.
        // Every visible formation still occupies its tile.
        if (ctx.theater_rollout && !t.occupant_side) t.occupant_side = SimTile::bystander;
    }
    if (ctx.theater_rollout) prepare_passage(position, ctx);

    // Resolve diplomatic eligibility once for each visible source of support.
    // Two armies hostile to the observer may also be hostile to one another.
    auto& support = ctx.support;
    support.any = false;
    support.by_origin.fill({});
    support.boundary.clear();
    // Store only information the current observer may use. Project external
    // affiliations once, relative to each actor, not to the observer's side.
    auto& links = ctx.relations;
    links.reset();
    const auto affiliation = [&](int other, auto predicate) {
        std::uint16_t mask = predicate(position, country, other) ? 1 : 0;
        for (int s = 0; s < st.enemy_count; ++s) {
            const auto& t = st.tiles[st.enemies[s].tile_idx];
            const auto force = position.tiles[t.world_tile].force_country();
            if (force && predicate(position, *force, other))
                mask |= static_cast<std::uint16_t>(1u << (s + 1));
        }
        return mask;
    };
    auto equipment = [&](const CombatTileSnapshot& cell, int side) {
        LocalEquipmentSupport::Bonus bonus{};
        if (!cell.unit || !cell.unit->commander || !cell.force_country()) return bonus;
        bonus.attack = equipment_bonus_safe(definitions, *cell.unit, 14, std::nullopt);
        bonus.defense = equipment_bonus_safe(definitions, *cell.unit, 15, std::nullopt);
        if (!bonus.attack && !bonus.defense) return bonus;
        if (ctx.theater_rollout) {
            bonus.recipients = affiliation(*cell.force_country(), countries_allied);
        } else if (side == 1 || side == 3) {
            bonus.recipients = 1;
        } else if (side == 2) {
            bonus.recipients = 0xfffe;
        }
        support.any |= bonus.recipients != 0;
        return bonus;
    };

    // Wire local neighbor indices and strictly fog-safe external boundary masks.
    for (int i = 0; i < st.tile_count; ++i) {
        auto& t = st.tiles[static_cast<std::size_t>(i)];
        if (t.occupant_side) support.by_origin[i] = equipment(position.tiles[t.world_tile], t.occupant_side);
        const auto world_nbrs = position.grid.neighbors(t.world_tile);
        for (int d = 0; d < 6; ++d) {
            const int nw = world_nbrs[static_cast<std::size_t>(d)];
            if (nw < 0) continue;
            const auto& ncell = position.tiles[static_cast<std::size_t>(nw)];
            if (!ncell.active) continue;
            t.active_nbr_mask |= static_cast<std::uint8_t>(1u << d);
            const std::int8_t li = ctx.tile_map.find(nw);
            t.nbr[static_cast<std::size_t>(d)] = li;
            // A pair of stationary owners has no actor bit. A capture
            // replaces one endpoint with an actor and uses its new rights.
            if (ctx.passage.theater_diplomacy && li >= 0 && t.host && st.tiles[li].host &&
                is_trench_or_bunker(t.installation) && is_trench_or_bunker(st.tiles[li].installation) &&
                countries_allied(position, *position.tiles[t.world_tile].country, *ncell.country))
                links.original_links[i] |= static_cast<std::uint8_t>(1u << d);
            if (li < 0) {
                // External tile outside 96-tile local overlay: strictly fog-safe reads only!
                const bool vis_nb = is_tile_directly_visible(position, vis, nw);
                if (vis_nb && ncell.unit && ncell.force_country()) {
                    const int fc = *ncell.force_country();
                    int side = 0;
                    if (fc == country || countries_allied(position, country, fc)) {
                        t.ext_friendly_unit_mask |= static_cast<std::uint8_t>(1u << d);
                        side = 1;
                    } else if (countries_hostile(position, country, fc)) {
                        t.ext_hostile_unit_mask |= static_cast<std::uint8_t>(1u << d);
                        side = 2;
                    }
                    if (ctx.passage.theater_diplomacy)
                        links.record(i, d).enemies = affiliation(fc, countries_hostile);
                    const auto bonus = equipment(ncell, side);
                    if (bonus.recipients) support.boundary.push_back({i, bonus});
                }
                if ((vis_nb || ncell.terrain_id != 1 || ncell.construction) && ncell.country &&
                    (vis_nb || *ncell.country == country ||
                     countries_allied(position, country, *ncell.country))) {
                    if (is_trench_or_bunker(ncell.installation) &&
                        (!position.dynamic_battlefield || ncell.installation_durability >= 30)) {
                        if (ctx.passage.theater_diplomacy && ncell.terrain_id != 1 &&
                            is_trench_or_bunker(t.installation)) {
                            if (t.host && countries_allied(position, *position.tiles[t.world_tile].country, *ncell.country))
                                links.original_links[i] |= static_cast<std::uint8_t>(1u << d);
                            links.record(i, d).allies = affiliation(*ncell.country, countries_allied);
                        }
                        if (*ncell.country == country || countries_allied(position, country, *ncell.country)) {
                            t.ext_friendly_trench_mask |= static_cast<std::uint8_t>(1u << d);
                        } else if (countries_hostile(position, country, *ncell.country)) {
                            t.ext_hostile_trench_mask |= static_cast<std::uint8_t>(1u << d);
                        }
                    }
                }
            }
        }
    }

    // Collect nearby unseen epistemic danger threats (strictly for danger aversion).
    ctx.epistemic_threat_count = 0;
    for (const auto& ep : scan.epistemic_threats) {
        if (ctx.epistemic_threat_count >= kMaxEpistemicThreats) break;
        if (position.grid.distance(anchor_tile, ep.tile) <= 5) {
            ctx.epistemic_threats[static_cast<std::size_t>(ctx.epistemic_threat_count++)] = ep;
        }
    }

    // Build A3N action portfolios for every friendly unit in the cluster (reusing cached MovementSearch).
    if (ctx.mission_weight > 0) {
        const auto& anchor = *position.tiles[static_cast<std::size_t>(anchor_tile)].unit;
        const CommanderSnapshot* officer = anchor.commander ? &*anchor.commander : nullptr;
        if (directive && directive->lead_commander_id >= 0 &&
            (!officer || officer->definition_id != directive->lead_commander_id)) {
            for (int tile : formation_tiles(position, country)) {
                const auto& cell = position.tiles[static_cast<std::size_t>(tile)];
                if (cell.force_country() == country && cell.unit && cell.unit->commander &&
                    cell.unit->commander->definition_id == directive->lead_commander_id) {
                    officer = &*cell.unit->commander;
                    break;
                }
            }
        }
        if (officer) apply_commander_style(ctx, *officer);
    }
    for (int f = 0; f < st.friendly_count; ++f) {
        const int cap = (ctx.friendly_tiers[static_cast<std::size_t>(f)] == UnitAbstractionTier::pivotal)
            ? std::clamp(config.max_pivotal_actions, 1, kMaxUnitActions)
            : std::clamp(config.max_active_actions, 1, kMaxUnitActions);
        const MovementSearch* cached = ctx.friendly_can_move[static_cast<std::size_t>(f)]
            ? &reach_cache[static_cast<std::size_t>(f)]
            : nullptr;
        build_unit_portfolio(ctx, f, position, definitions, country, vis, cap, cached);
    }

    return true;
}

// -----------------------------------------------------------------------------
// Paper #4 Evolutionary Operators: Seeded Doctrines, OX1, Action Crossover,
// 3 Mutation Operators, and Automatic Clear->Occupy & Unblock Tactical Repair
// -----------------------------------------------------------------------------

} // namespace ew4::rules::oep_detail
