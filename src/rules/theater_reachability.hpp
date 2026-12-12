#pragma once

#include "rules/ai_allegiance.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/movement.hpp"
#include <algorithm>
#include <cstdint>
#include <limits>
#include <map>
#include <queue>
#include <tuple>
#include <utility>
#include <vector>

namespace ew4::rules::theater_search {

class ReachabilityCache {
  public:
    ReachabilityCache(const CombatSnapshot &board, const CombatDefinitions &defs,
                      const std::vector<std::uint8_t> &visible, int max_turns)
        : board_(board), defs_(defs), visible_(visible), max_turns_(std::max(1, max_turns)) {
        min_land_cost_ = std::max(0, defs.terrain_movement.at(0));
        for (const auto &tile : board.tiles)
            if (tile.active && tile.terrain_id != 1) min_land_cost_ = std::min(min_land_cost_, tile.movement_cost);
    }

    struct Route {
        int turns = 99;
        std::vector<int> tiles{};
    };

    const Route &route(int source, int target, bool = false) { return route_impl(source, target, 0); }

    const Route &route_attack(int source, int target) { return route_impl(source, target, 1); }

    // Like route_attack, and for naval units targeting an unoccupied dry hex also checks whether
    // the ship can reach a legal firing hex within [min_range, max_range] (filtering landlocked-lake
    // ships while preserving open-sea coastal bombardment threats).
    const Route &route_threat(int source, int target) { return route_impl(source, target, 2); }

    const Route &route_virtual(int source, int target, int actor_country, ArmyCategory cat, int movement,
                               bool transported, bool attack_only = false, int obs_min_range = -1,
                               int obs_max_range = -1) {
        const int horizon = max_turns_;
        const int cat_id = static_cast<int>(cat);
        const int mov = (cat == ArmyCategory::fort || movement <= 0) ? 0 : movement;
        const bool has_obs_range = obs_min_range >= 0 && obs_max_range >= obs_min_range;
        const auto [min_range, max_range] =
            has_obs_range ? std::pair<int, int>{obs_min_range, obs_max_range} : category_attack_range(cat, mov);
        const auto key = std::tuple{source, target, actor_country, cat_id, transported ? 1 : 0, mov, horizon,
                                    attack_only ? 1 : 0, min_range, max_range};
        const auto [entry, fresh] = virtual_routes_.try_emplace(key);
        auto &route = entry->second;
        if (!fresh || mov <= 0 || source < 0 || target < 0 || source >= board_.grid.tile_count() ||
            target >= board_.grid.tile_count() || actor_country < 0 || !board_.countries.contains(actor_country)) {
            return route;
        }
        if (outside_march_radius(source, target, cat, transported, mov, horizon, max_range)) return route;
        const bool target_occupied = visible_[target] && board_.tiles[target].unit.has_value();
        const bool target_hostile = target_occupied && target_occupied_by_hostile(actor_country, target);
        const int d0 = board_.grid.distance(source, target);
        const bool in_place_ready =
            (source == target) ||
            (target_occupied && (target_hostile ? (d0 >= min_range && d0 <= max_range) : (d0 == 1)));
        if (in_place_ready) {
            route = {1, {source}};
            return route;
        }
        CombatUnitSnapshot ghost{};
        ghost.definition_index = representative_def_index(cat);
        ghost.movement = mov;
        ghost.transported = transported;
        const bool direct_ok =
            (!target_occupied || !target_hostile ||
             (!attack_only && 1 >= min_range && 1 <= max_range) ||
             (attack_only && min_range <= 1 && max_range == 1));
        if (direct_ok && !transported &&
            direct_march(source, target, actor_country, cat, mov, horizon, target_occupied, route))
            return route;
        const auto skey = std::tuple{source, actor_country, cat_id, transported ? 1 : 0, mov, horizon};
        auto [cached, inserted] = virtual_searches_.try_emplace(skey);
        if (inserted) {
            cached->second = init_multiturn_search(source, actor_country, ghost, mov, horizon);
        }
        return resolve_route_from_multiturn(target, actor_country, ghost, min_range, max_range, attack_only,
                                            target_hostile, cached->second, route);
    }

    // Certify only the cheap distance rejection in route_impl. A failed search
    // inside this bound still consumes its probe, even when ETA is also 99.
    bool beyond_march_radius(int source, int target) const {
        if (source < 0 || target < 0 || source >= board_.grid.tile_count() || target >= board_.grid.tile_count() ||
            !visible_[source]) return false;
        const auto &origin = board_.tiles[source];
        if (!origin.unit || !origin.force_country()) return false;
        const auto &army = defs_.armies.at(origin.unit->definition_index);
        return army.category != ArmyCategory::fort && army.movement > 0 &&
               outside_march_radius(source, target, army.category, origin.unit->transported, army.movement,
                                    max_turns_, army.maximum_range);
    }

    // An adjacent staging hex may be usable for a local order but insufficient
    // to commit reinforcement strength to another front.
    int reserve_arrival_turns(int source, int target);

    bool can_send_reserve(int source, int target) {
        const int eta = reserve_arrival_turns(source, target);
        return eta < 99 && eta <= max_turns_;
    }

  private:
    struct MultiTurnNode {
        int tile = -1;
        int parent = -1;
        int turn = 0;
        int remaining = 0;
    };

    struct MultiTurnSearch {
        int source = -1;
        int actor_country = -1;
        CombatUnitSnapshot unit{};
        int movement = 0;
        int horizon = 0;
        int expanded_turns = 0;
        bool exact_mode = false;
        ArmyCategory cat = ArmyCategory::infantry;
        bool geography = false;
        bool theater_dip = false;
        int inf_move_cost = 0;
        std::vector<std::uint8_t> can_stack_cache{};
        std::vector<std::uint8_t> can_enter_cache{};
        std::vector<MultiTurnNode> nodes{};
        std::vector<int> endpoint_indices{}; // indices into `nodes` of best legal (vacant) endpoints
        std::vector<int> frontier{};         // node indices of endpoints at `expanded_turns`
        std::map<int, int> best_node_by_tile{};

        std::vector<int> path_to_index(int idx) const {
            std::vector<int> path;
            for (int cur = idx; cur >= 0; cur = nodes[static_cast<std::size_t>(cur)].parent) {
                path.push_back(nodes[static_cast<std::size_t>(cur)].tile);
            }
            std::reverse(path.begin(), path.end());
            return path;
        }
    };

    int min_land_cost_ = 0;

    static bool edge_set(std::uint8_t mask, int direction) noexcept { return (mask & (1U << direction)) != 0; }

    const Route &route_impl(int source, int target, int mode) {
        const int horizon = max_turns_;
        const bool attack_only = mode != 0;
        const auto [entry, fresh] = routes_.try_emplace({source, target, horizon, mode});
        auto &route = entry->second;
        if (!fresh || source < 0 || target < 0 || source >= board_.grid.tile_count() ||
            target >= board_.grid.tile_count() || !visible_[source]) {
            return route;
        }
        const auto &origin = board_.tiles[source];
        if (!origin.unit || !origin.force_country()) return route;
        const auto &unit = *origin.unit;
        const int actor_country = *origin.force_country();
        const auto &army = defs_.armies.at(unit.definition_index);
        const auto category = army.category;
        const int raw_movement = army.movement;
        if (category == ArmyCategory::fort || raw_movement <= 0) return route;
        const int movement = raw_movement;
        const int min_range = army.minimum_range;
        const int max_range = army.maximum_range;
        if (outside_march_radius(source, target, category, unit.transported, movement, horizon, max_range)) {
            return route;
        }
        const bool target_sea = board_.tiles[static_cast<std::size_t>(target)].terrain_id == 1;
        const bool dry_only = category != ArmyCategory::navy && !unit.transported && origin.terrain_id != 1;
        const bool sea_only = category == ArmyCategory::navy;
        const bool target_occupied = visible_[target] && board_.tiles[target].unit.has_value();
        const bool target_hostile = target_occupied && target_occupied_by_hostile(actor_country, target);
        const bool force_range_shot = (mode == 2 && sea_only && !target_sea);
        const bool eff_occupied = target_occupied || force_range_shot;
        const bool eff_hostile = target_hostile || force_range_shot;
        const int d0 = board_.grid.distance(source, target);
        const bool in_place_ready =
            (source == target) ||
            (eff_occupied && (eff_hostile ? (d0 >= min_range && d0 <= max_range) : (d0 == 1)));
        if (in_place_ready) {
            route = {1, {source}};
            return route;
        }
        // O(1) mathematical domain short-circuit (exact: zero behavioral change vs full search):
        // unembarked dry land units cannot enter sea tiles; ships cannot enter dry land tiles.
        if (dry_only && target_sea) {
            if (!eff_occupied) return route;
            const int check_r = eff_hostile ? std::max(1, max_range) : 1;
            if (check_r <= 2 && !has_active_terrain_within(target, /*want_sea=*/false, check_r)) return route;
        } else if (sea_only && !target_sea) {
            if (!eff_occupied) return route;
            const int check_r = eff_hostile ? std::max(1, max_range) : 1;
            if (check_r <= 2 && !has_active_terrain_within(target, /*want_sea=*/true, check_r)) return route;
        }
        const bool direct_ok =
            !force_range_shot &&
            (!target_occupied || !target_hostile ||
             (!attack_only && 1 >= min_range && 1 <= max_range) ||
             (attack_only && min_range <= 1 && max_range == 1));
        if (direct_ok && !unit.commander && !unit.transported &&
            direct_march(source, target, actor_country, category, movement, horizon, target_occupied, route))
            return route;
        auto [cached, inserted] = searches_.try_emplace({source, horizon});
        if (inserted) cached->second = init_multiturn_search(source, actor_country, unit, movement, horizon);
        return resolve_route_from_multiturn(target, actor_country, unit, min_range, max_range, attack_only,
                                            target_hostile, cached->second, route, force_range_shot);
    }

    int fast_entry_cost_for(const MultiTurnSearch &s, int destination, int entry_direction) const {
        const auto &tile = board_.tiles[static_cast<std::size_t>(destination)];
        const bool can_see_unit = visible_[static_cast<std::size_t>(destination)] > 0;
        if (can_see_unit && tile.unit) {
            if (!tile.country) return -1;
            const int fc = s.theater_dip ? *tile.force_country() : *tile.country;
            if (fc < 0 || static_cast<std::size_t>(fc) >= s.can_stack_cache.size() ||
                !s.can_stack_cache[static_cast<std::size_t>(fc)]) {
                return -1;
            }
        }
        if (s.theater_dip && (tile.terrain_id != 1 || tile.construction) && tile.country) {
            const int tc = *tile.country;
            if (tc < 0 || static_cast<std::size_t>(tc) >= s.can_enter_cache.size() ||
                !s.can_enter_cache[static_cast<std::size_t>(tc)]) {
                return -1;
            }
        }
        if (tile.terrain_id == 1) {
            if (edge_set(tile.sea_blocked_edges, entry_direction)) return -1;
            return (s.cat == ArmyCategory::navy || s.unit.transported) ? 1 : -1;
        }
        if (s.cat == ArmyCategory::navy) return -1;
        const int fort_delay = (can_see_unit && tile.installation)
                                   ? fortification_movement_penalty(board_, destination, s.actor_country, s.cat)
                                   : 0;
        if (s.cat == ArmyCategory::infantry || s.geography) return s.inf_move_cost + fort_delay;
        return tile.movement_cost + fort_delay;
    }

    // Attempts the O(|V|) single-pass uniform-cost multi-turn wavefront.
    // Returns true iff NO FIFO-vs-Dijkstra hazard occurred (zero unbridged rivers, zero sea/land
    // transitions, uniform positive edge cost <= movement, and single-turn hex ball strictly below
    // movement.cpp's 4000-node capacity), in which case `s` is mathematically identical to exact
    // per-turn `query_movement` expansion across all `horizon` turns (including multi-turn transit
    // through friendly-occupied hexes!).
    bool try_fast_uniform_wavefront(MultiTurnSearch &s) const {
        if (s.unit.transported || s.movement <= 0 || s.horizon <= 0) return false;
        const int min_possible_cost =
            (s.cat == ArmyCategory::navy)
                ? 1
                : ((s.cat == ArmyCategory::infantry || s.geography) ? s.inf_move_cost : min_land_cost_);
        if (min_possible_cost <= 0 || min_possible_cost > s.movement) return false;
        const int max_stride = s.movement / min_possible_cost;
        // Hex ball 1 + 3*r*(r+1) < 4000 iff r <= 36 (direct comparison avoids int64 overflow for extreme mobility).
        constexpr int kMaxUnboundedHexRadius = 36;
        if (max_stride > kMaxUnboundedHexRadius) return false;

        const std::size_t n_tiles = board_.tiles.size();
        thread_local std::vector<std::uint32_t> wf_vacant_settled;
        thread_local std::vector<std::uint32_t> wf_turn_stamp;
        thread_local std::vector<int> wf_turn_rem;
        thread_local std::uint32_t cur_wf_stamp = 0;
        thread_local std::uint32_t cur_turn_stamp = 0;
        if (wf_vacant_settled.size() < n_tiles) {
            wf_vacant_settled.assign(n_tiles, 0);
            wf_turn_stamp.assign(n_tiles, 0);
            wf_turn_rem.assign(n_tiles, std::numeric_limits<int>::min());
            cur_wf_stamp = 0;
            cur_turn_stamp = 0;
        }
        if (++cur_wf_stamp == 0) {
            std::fill(wf_vacant_settled.begin(), wf_vacant_settled.end(), 0);
            cur_wf_stamp = 1;
        }

        int seen_cost = -1;
        s.nodes.clear();
        s.endpoint_indices.clear();
        s.best_node_by_tile.clear();
        s.nodes.push_back({s.source, -1, 0, s.movement});
        wf_vacant_settled[static_cast<std::size_t>(s.source)] = cur_wf_stamp;
        s.best_node_by_tile[s.source] = 0;

        std::vector<int> frontier{0};
        std::vector<int> next_frontier;
        std::vector<int> turn_q;
        next_frontier.reserve(128);
        turn_q.reserve(256);

        for (int turn = 1; turn <= s.horizon && !frontier.empty(); ++turn) {
            next_frontier.clear();
            turn_q.clear();
            if (++cur_turn_stamp == 0) {
                std::fill(wf_turn_stamp.begin(), wf_turn_stamp.end(), 0);
                cur_turn_stamp = 1;
            }
            // Seed turn from frontier (all have identical remaining = movement).
            for (int f_idx : frontier) {
                const int u = s.nodes[static_cast<std::size_t>(f_idx)].tile;
                const auto nbrs = board_.grid.neighbors(u);
                for (int dir = 0; dir < 6; ++dir) {
                    const int v = nbrs[static_cast<std::size_t>(dir)];
                    if (v < 0) continue;
                    const std::size_t vi = static_cast<std::size_t>(v);
                    // Only previously settled VACANT stops are locked across turns; friendly-occupied
                    // transit tiles remain traversable with refreshed budget on subsequent turns.
                    if (wf_vacant_settled[vi] == cur_wf_stamp) continue;
                    const auto &vcell = board_.tiles[vi];
                    if (!vcell.active) continue;
                    const int entry = (dir + 3) % 6;
                    const int cost = fast_entry_cost_for(s, v, entry);
                    if (cost < 0) continue;
                    if (edge_set(vcell.river_edges, entry)) {
                        const auto bridges = static_cast<std::uint8_t>(vcell.bridge_edges[0] | vcell.bridge_edges[1] |
                                                                       vcell.bridge_edges[2]);
                        if (!edge_set(bridges, entry)) return false; // Unbridged river -> exact mode
                    }
                    if (seen_cost < 0) seen_cost = (cost > 0 ? cost : min_possible_cost);
                    if (cost <= 0 || cost != seen_cost || cost > s.movement) return false; // Variable/expensive cost -> exact mode
                    const int rem = s.movement - cost;
                    const bool seen_now = (wf_turn_stamp[vi] == cur_turn_stamp);
                    if (seen_now && wf_turn_rem[vi] >= rem) continue;
                    if (seen_now) return false;
                    const int nidx = static_cast<int>(s.nodes.size());
                    s.nodes.push_back({v, f_idx, turn, rem});
                    wf_turn_stamp[vi] = cur_turn_stamp;
                    wf_turn_rem[vi] = rem;
                    const bool v_vacant = !(visible_[vi] && vcell.unit);
                    if (v_vacant) {
                        wf_vacant_settled[vi] = cur_wf_stamp;
                        s.best_node_by_tile.emplace(v, nidx);
                        s.endpoint_indices.push_back(nidx);
                        next_frontier.push_back(nidx);
                    }
                    if (rem >= min_possible_cost) turn_q.push_back(nidx);
                }
            }
            for (std::size_t head = 0; head < turn_q.size(); ++head) {
                const int cur_idx = turn_q[head];
                const auto cur = s.nodes[static_cast<std::size_t>(cur_idx)];
                const auto nbrs = board_.grid.neighbors(cur.tile);
                for (int dir = 0; dir < 6; ++dir) {
                    const int v = nbrs[static_cast<std::size_t>(dir)];
                    if (v < 0) continue;
                    const std::size_t vi = static_cast<std::size_t>(v);
                    if (wf_vacant_settled[vi] == cur_wf_stamp) continue;
                    const auto &vcell = board_.tiles[vi];
                    if (!vcell.active) continue;
                    const int entry = (dir + 3) % 6;
                    const int cost = fast_entry_cost_for(s, v, entry);
                    if (cost < 0) continue;
                    if (edge_set(vcell.river_edges, entry)) {
                        const auto bridges = static_cast<std::uint8_t>(vcell.bridge_edges[0] | vcell.bridge_edges[1] |
                                                                       vcell.bridge_edges[2]);
                        if (!edge_set(bridges, entry)) return false; // Unbridged river -> exact mode
                    }
                    if (cost <= 0 || cost != seen_cost) return false; // Variable cost -> exact mode
                    if (cost > cur.remaining) continue;
                    const int rem = cur.remaining - cost;
                    const bool seen_now = (wf_turn_stamp[vi] == cur_turn_stamp);
                    if (seen_now) {
                        if (wf_turn_rem[vi] >= rem) continue;
                        return false;
                    }
                    const int nidx = static_cast<int>(s.nodes.size());
                    s.nodes.push_back({v, cur_idx, turn, rem});
                    wf_turn_stamp[vi] = cur_turn_stamp;
                    wf_turn_rem[vi] = rem;
                    const bool v_vacant = !(visible_[vi] && vcell.unit);
                    if (v_vacant) {
                        wf_vacant_settled[vi] = cur_wf_stamp;
                        s.best_node_by_tile.emplace(v, nidx);
                        s.endpoint_indices.push_back(nidx);
                        next_frontier.push_back(nidx);
                    }
                    if (rem >= min_possible_cost) turn_q.push_back(nidx);
                }
            }
            frontier.swap(next_frontier);
        }
        s.expanded_turns = s.horizon;
        s.frontier.clear();
        return true;
    }

    MultiTurnSearch init_multiturn_search(int source, int actor_country, const CombatUnitSnapshot &unit, int movement,
                                          int horizon) const {
        MultiTurnSearch out;
        const std::size_t n_tiles = board_.tiles.size();
        if (source < 0 || static_cast<std::size_t>(source) >= n_tiles || movement <= 0 || horizon <= 0) return out;
        const auto cat = defs_.armies.at(unit.definition_index).category;
        if (cat == ArmyCategory::fort) return out;
        out.source = source;
        out.actor_country = actor_country;
        out.unit = unit;
        out.movement = movement;
        out.horizon = horizon;
        out.cat = cat;
        out.geography = commander_has_skill(defs_, unit, 1) || commander_has_item_function(defs_, unit, 0);
        out.theater_dip = uses_theater_diplomacy(board_);
        out.inf_move_cost = defs_.terrain_movement.at(0);
        const int active_group = board_.countries.at(actor_country).relationship_group;

        int max_cid = 0;
        for (const auto &[cid, nat] : board_.countries) {
            (void)nat;
            if (cid > max_cid) max_cid = cid;
        }
        out.can_stack_cache.assign(static_cast<std::size_t>(max_cid + 1), 0);
        out.can_enter_cache.assign(static_cast<std::size_t>(max_cid + 1), 0);
        for (const auto &[cid, nat] : board_.countries) {
            if (cid < 0) continue;
            const std::size_t idx = static_cast<std::size_t>(cid);
            if (out.theater_dip) {
                const bool pass = countries_can_pass(board_, actor_country, cid);
                out.can_stack_cache[idx] = pass ? 1 : 0;
                out.can_enter_cache[idx] = (pass || countries_hostile(board_, actor_country, cid)) ? 1 : 0;
            } else {
                out.can_stack_cache[idx] = (nat.relationship_group == active_group) ? 1 : 0;
                out.can_enter_cache[idx] = 1;
            }
        }
        out.nodes.reserve(256);
        if (try_fast_uniform_wavefront(out)) {
            return out;
        }
        // Reset cleanly for lazy exact per-turn `query_movement` FIFO expansion.
        out.exact_mode = true;
        out.expanded_turns = 0;
        out.nodes.clear();
        out.endpoint_indices.clear();
        out.best_node_by_tile.clear();
        out.frontier.clear();
        out.nodes.push_back({source, -1, 0, movement});
        out.frontier.push_back(0);
        out.best_node_by_tile[source] = 0;
        return out;
    }

    // Expands exactly one legal turn layer (`expanded_turns + 1`) by executing the exact single-turn
    // FIFO BFS of `movement.cpp::query_movement` from every frontier stop, sharing country caches and
    // thread-local stamp arrays across calls (0 heap allocations per inner leg).
    void expand_one_turn(MultiTurnSearch &s) const {
        if (s.expanded_turns >= s.horizon || s.frontier.empty()) {
            s.expanded_turns = s.horizon;
            return;
        }
        const int next_turn = s.expanded_turns + 1;
        const std::size_t n_tiles = board_.tiles.size();

        struct LocalNode {
            int tile;
            int parent;
            int remaining;
        };
        thread_local std::vector<std::uint32_t> inner_stamp;
        thread_local std::vector<int> inner_idx;
        thread_local std::uint32_t cur_inner_stamp = 0;
        thread_local std::vector<LocalNode> local_nodes;
        if (inner_stamp.size() < n_tiles) {
            inner_stamp.assign(n_tiles, 0);
            inner_idx.assign(n_tiles, -1);
            cur_inner_stamp = 0;
        }
        constexpr std::size_t kCapacity = 4000;

        std::vector<int> next_frontier;
        next_frontier.reserve(s.frontier.size() * 3 + 16);

        for (int f_idx : s.frontier) {
            const int leg_origin = s.nodes[static_cast<std::size_t>(f_idx)].tile;
            const bool origin_sea = board_.tiles[static_cast<std::size_t>(leg_origin)].terrain_id == 1;
            const int budget = (s.unit.transported && origin_sea) ? 2 : s.movement;
            if (budget <= 0) continue;

            if (++cur_inner_stamp == 0) {
                std::fill(inner_stamp.begin(), inner_stamp.end(), 0);
                cur_inner_stamp = 1;
            }
            local_nodes.clear();
            local_nodes.push_back({leg_origin, -1, budget});
            inner_stamp[static_cast<std::size_t>(leg_origin)] = cur_inner_stamp;
            inner_idx[static_cast<std::size_t>(leg_origin)] = 0;

            for (std::size_t current = 0; current < local_nodes.size(); ++current) {
                const auto node = local_nodes[current];
                const auto neighbors = board_.grid.neighbors(node.tile);
                const bool node_sea = board_.tiles[static_cast<std::size_t>(node.tile)].terrain_id == 1;
                for (int direction = 0; direction < 6; ++direction) {
                    const int nb = neighbors[static_cast<std::size_t>(direction)];
                    if (nb < 0) continue;
                    const std::size_t nbi = static_cast<std::size_t>(nb);
                    const bool seen = (inner_stamp[nbi] == cur_inner_stamp);
                    const int existing = seen ? inner_idx[nbi] : -1;
                    if (existing >= 0 &&
                        (static_cast<std::size_t>(existing) <= current ||
                         local_nodes[static_cast<std::size_t>(existing)].remaining >= node.remaining)) {
                        continue;
                    }
                    const auto &tile = board_.tiles[nbi];
                    if (!tile.active) continue;
                    const int entry = (direction + 3) % 6;
                    int cost = fast_entry_cost_for(s, nb, entry);
                    if (cost < 0) continue;
                    if (s.unit.transported && (node_sea != (tile.terrain_id == 1))) cost = budget;
                    if (edge_set(tile.river_edges, entry)) {
                        const auto bridges = static_cast<std::uint8_t>(tile.bridge_edges[0] | tile.bridge_edges[1] |
                                                                       tile.bridge_edges[2]);
                        if (!edge_set(bridges, entry)) cost = budget;
                    }
                    if (cost > node.remaining && (node.remaining <= 0 || current != 0)) continue;
                    const std::int64_t rem64 = static_cast<std::int64_t>(node.remaining) - cost;
                    if (rem64 < std::numeric_limits<int>::min() || rem64 > std::numeric_limits<int>::max()) continue;
                    const LocalNode cand{nb, static_cast<int>(current), static_cast<int>(rem64)};
                    if (existing >= 0) {
                        if (static_cast<std::size_t>(existing) > current &&
                            local_nodes[static_cast<std::size_t>(existing)].remaining < cand.remaining) {
                            local_nodes[static_cast<std::size_t>(existing)] = cand;
                        }
                    } else if (local_nodes.size() < kCapacity) {
                        inner_stamp[nbi] = cur_inner_stamp;
                        inner_idx[nbi] = static_cast<int>(local_nodes.size());
                        local_nodes.push_back(cand);
                    }
                }
            }

            // Record every legal vacant destination discovered in this exact 1-turn movement leg.
            for (std::size_t idx = 1; idx < local_nodes.size(); ++idx) {
                const int dst = local_nodes[idx].tile;
                const std::size_t di = static_cast<std::size_t>(dst);
                if (visible_[di] && board_.tiles[di].unit) continue;
                const int rem = local_nodes[idx].remaining;
                const auto it = s.best_node_by_tile.find(dst);
                if (it != s.best_node_by_tile.end()) {
                    const auto &prev = s.nodes[static_cast<std::size_t>(it->second)];
                    if (prev.turn < next_turn || (prev.turn == next_turn && prev.remaining >= rem)) continue;
                }
                // Materialize the local leg path chain onto `s.nodes` rooted at `f_idx`.
                std::vector<int> rev_local;
                for (int c = static_cast<int>(idx); c > 0; c = local_nodes[static_cast<std::size_t>(c)].parent) {
                    rev_local.push_back(c);
                }
                int parent_global = f_idx;
                for (auto rit = rev_local.rbegin(); rit != rev_local.rend(); ++rit) {
                    const auto &ln = local_nodes[static_cast<std::size_t>(*rit)];
                    const int new_idx = static_cast<int>(s.nodes.size());
                    s.nodes.push_back({ln.tile, parent_global, next_turn, ln.remaining});
                    parent_global = new_idx;
                }
                if (it == s.best_node_by_tile.end()) {
                    s.best_node_by_tile.emplace(dst, parent_global);
                    s.endpoint_indices.push_back(parent_global);
                    next_frontier.push_back(parent_global);
                } else {
                    const int old_idx = it->second;
                    it->second = parent_global;
                    for (int &ep : s.endpoint_indices) {
                        if (ep == old_idx) {
                            ep = parent_global;
                            break;
                        }
                    }
                    for (int &nf : next_frontier) {
                        if (nf == old_idx) {
                            nf = parent_global;
                            break;
                        }
                    }
                }
            }
        }
        s.expanded_turns = next_turn;
        s.frontier.swap(next_frontier);
    }

    std::pair<int, int> category_attack_range(ArmyCategory cat, int mov = 0) const noexcept {
        int min_r = std::numeric_limits<int>::max();
        int max_r = 0;
        if (mov > 0) {
            for (const auto &a : defs_.armies) {
                if (a.category == cat && a.movement == mov) {
                    min_r = std::min(min_r, a.minimum_range);
                    max_r = std::max(max_r, a.maximum_range);
                }
            }
            if (max_r > 0 && min_r <= max_r) return {min_r, max_r};
        }
        min_r = std::numeric_limits<int>::max();
        max_r = 0;
        for (const auto &a : defs_.armies) {
            if (a.category == cat) {
                min_r = std::min(min_r, a.minimum_range);
                max_r = std::max(max_r, a.maximum_range);
            }
        }
        if (max_r <= 0 || min_r > max_r) return {1, 1};
        return {min_r, max_r};
    }

    bool has_active_terrain_within(int center, bool want_sea, int radius) const noexcept {
        for (int n1 : board_.grid.neighbors(center)) {
            if (n1 < 0) continue;
            const auto &c1 = board_.tiles[static_cast<std::size_t>(n1)];
            if (c1.active && (c1.terrain_id == 1) == want_sea) return true;
            if (radius >= 2) {
                for (int n2 : board_.grid.neighbors(n1)) {
                    if (n2 < 0 || n2 == center) continue;
                    const auto &c2 = board_.tiles[static_cast<std::size_t>(n2)];
                    if (c2.active && (c2.terrain_id == 1) == want_sea) return true;
                }
            }
        }
        return false;
    }

    bool target_occupied_by_hostile(int actor_country, int target) const {
        const auto &cell = board_.tiles[static_cast<std::size_t>(target)];
        if (!visible_[static_cast<std::size_t>(target)] || !cell.unit || !cell.force_country()) return false;
        const int tc = *cell.force_country();
        if (uses_theater_diplomacy(board_)) {
            return countries_hostile(board_, actor_country, tc);
        }
        if (board_.countries.contains(actor_country) && board_.countries.contains(tc)) {
            return board_.countries.at(actor_country).relationship_group !=
                   board_.countries.at(tc).relationship_group;
        }
        return false;
    }

    bool standoff_terrain_passable(int node_tile, int target, int actor_country, ArmyCategory cat, bool transported,
                                   bool geography) const {
        const MovementQuery ignore_units{actor_country, false, 0, visible_, MovementVisibilityMode::fog_mask_units};
        const auto nbs = board_.grid.neighbors(node_tile);
        for (int dir1 = 0; dir1 < 6; ++dir1) {
            const int mid = nbs[static_cast<std::size_t>(dir1)];
            if (mid < 0 || !board_.tiles[static_cast<std::size_t>(mid)].active) continue;
            if (board_.grid.distance(mid, target) != 1) continue;
            if (movement_entry_cost(board_, defs_, mid, (dir1 + 3) % 6, cat, transported, geography, ignore_units) < 0)
                continue;
            const auto mid_nbs = board_.grid.neighbors(mid);
            for (int dir2 = 0; dir2 < 6; ++dir2) {
                if (mid_nbs[static_cast<std::size_t>(dir2)] != target) continue;
                if (movement_entry_cost(board_, defs_, target, (dir2 + 3) % 6, cat, transported, geography,
                                        ignore_units) >= 0) {
                    return true;
                }
            }
        }
        return false;
    }

    bool outside_march_radius(int source, int target, ArmyCategory cat, bool transported, int movement, int horizon,
                              int max_range) const {
        const int cost = cat == ArmyCategory::navy || transported ? 1 : min_land_cost_;
        if (cost <= 0) return false;
        const int eff_mov = transported ? std::max(movement, 2) : movement;
        const std::int64_t limit = static_cast<std::int64_t>(std::max(1, eff_mov / cost)) * horizon +
                                   static_cast<std::int64_t>(std::max(2, max_range));
        return static_cast<std::int64_t>(board_.grid.distance(source, target)) > limit;
    }

    // A shortest-hex corridor of minimum-cost legal edges certifies its ETA without a flood fill.
    // Blocked corridors, variable costs and crossings defer to the exact multi-turn wavefront search.
    bool direct_march(int source, int target, int owner, ArmyCategory cat, int movement, int horizon, bool occupied,
                      Route &route) const {
        const int cost = cat == ArmyCategory::navy       ? 1
                         : cat == ArmyCategory::infantry ? defs_.terrain_movement.at(0)
                                                         : min_land_cost_;
        if (cost <= 0 || cost > movement) return false;
        const int stride = movement / cost;
        // Match movement.cpp::query_movement 4000-node capacity: 1 + 3*r*(r+1) < 4000 iff r <= 36 (overflow-free).
        constexpr int kMaxUnboundedHexRadius = 36;
        if (stride > kMaxUnboundedHexRadius) return false;
        const int steps = board_.grid.distance(source, target) - static_cast<int>(occupied);
        if (steps < 1 || steps > horizon * stride) return false;
        const MovementQuery query{owner, true, movement, visible_, MovementVisibilityMode::fog_mask_units};
        std::vector<int> path{source};
        path.reserve(steps + 1);
        for (int k = 1; k <= steps; ++k) {
            const auto neighbors = board_.grid.neighbors(path.back());
            int next = -1;
            for (int dir = 0; dir < 6; ++dir) {
                const int tile = neighbors[dir];
                if (tile < 0 || board_.grid.distance(tile, target) != steps - k + static_cast<int>(occupied)) continue;
                const auto &cell = board_.tiles[tile];
                if (!cell.active || (cell.river_edges & (1 << ((dir + 3) % 6)))) continue;
                if ((k % stride == 0 || k == steps) && visible_[tile] && cell.unit) continue;
                if (movement_entry_cost(board_, defs_, tile, (dir + 3) % 6, cat, false, false, query) != cost) continue;
                next = tile;
                break;
            }
            if (next < 0) return false;
            path.push_back(next);
        }
        route = {(steps + stride - 1) / stride, std::move(path)};
        return true;
    }

    std::size_t representative_def_index(ArmyCategory cat) const {
        for (std::size_t i = 0; i < defs_.armies.size(); ++i) {
            if (defs_.armies[i].category == cat) return i;
        }
        return 0;
    }

    const Route &resolve_route_from_multiturn(int target, int actor_country, const CombatUnitSnapshot &unit,
                                              int min_range, int max_range, bool attack_only, bool target_hostile,
                                              MultiTurnSearch &search, Route &route,
                                              bool force_range_shot = false) const {
        const auto cat = defs_.armies.at(unit.definition_index).category;
        const bool geography =
            commander_has_skill(defs_, unit, 1) || commander_has_item_function(defs_, unit, 0);
        const bool target_occupied = (visible_[target] && board_.tiles[target].unit.has_value()) || force_range_shot;
        const bool require_legal_shot = (attack_only && target_hostile) || force_range_shot;
        auto primary_suitable = [&](int tile) noexcept -> bool {
            if (!target_occupied) return tile == target;
            const int d = board_.grid.distance(tile, target);
            if (require_legal_shot) return d >= min_range && d <= max_range;
            if (target_hostile && min_range > 1) return d >= min_range && d <= max_range;
            return d == 1;
        };

        auto is_better = [&](int cand_idx, int best_idx) noexcept -> bool {
            if (best_idx < 0) return true;
            const auto &a = search.nodes[static_cast<std::size_t>(cand_idx)];
            const auto &b = search.nodes[static_cast<std::size_t>(best_idx)];
            if (a.turn != b.turn) return a.turn < b.turn;
            if (a.remaining != b.remaining) return a.remaining > b.remaining;
            return a.tile < b.tile;
        };

        auto find_best_primary = [&]() -> int {
            int best_primary = -1;
            if (!target_occupied) {
                const auto it = search.best_node_by_tile.find(target);
                if (it != search.best_node_by_tile.end() && it->second > 0) return it->second;
                return -1;
            }
            for (int idx : search.endpoint_indices) {
                const auto &node = search.nodes[static_cast<std::size_t>(idx)];
                if (primary_suitable(node.tile) && is_better(idx, best_primary)) {
                    best_primary = idx;
                }
            }
            return best_primary;
        };

        // Lazy turn-by-turn expansion: stop as soon as the earliest legal turn reaches a primary endpoint!
        int best_primary = find_best_primary();
        while (best_primary < 0 && search.expanded_turns < search.horizon && !search.frontier.empty()) {
            expand_one_turn(search);
            best_primary = find_best_primary();
        }
        if (best_primary >= 0) {
            const auto &chosen = search.nodes[static_cast<std::size_t>(best_primary)];
            route = {chosen.turn, search.path_to_index(best_primary)};
            return route;
        }

        if (target_occupied && !require_legal_shot) {
            int best_secondary = -1;
            for (int idx : search.endpoint_indices) {
                const auto &node = search.nodes[static_cast<std::size_t>(idx)];
                if (board_.grid.distance(node.tile, target) == 2 &&
                    ((target_hostile && max_range >= 2) ||
                     standoff_terrain_passable(node.tile, target, actor_country, cat, unit.transported, geography)) &&
                    is_better(idx, best_secondary)) {
                    best_secondary = idx;
                }
            }
            if (best_secondary >= 0) {
                const auto &chosen = search.nodes[static_cast<std::size_t>(best_secondary)];
                route = {chosen.turn, search.path_to_index(best_secondary)};
                return route;
            }
        }
        return route;
    }

    const CombatSnapshot &board_;
    const CombatDefinitions &defs_;
    const std::vector<std::uint8_t> &visible_;
    int max_turns_;
    std::map<std::tuple<int, int, int, int>, Route> routes_;
    std::map<int, bool> can_move_or_fire_;
    std::map<std::pair<int, int>, MultiTurnSearch> searches_;
    std::map<std::tuple<int, int, int, int, int, int, int, int, int, int>, Route> virtual_routes_;
    std::map<std::tuple<int, int, int, int, int, int>, MultiTurnSearch> virtual_searches_;
};

} // namespace ew4::rules::theater_search
