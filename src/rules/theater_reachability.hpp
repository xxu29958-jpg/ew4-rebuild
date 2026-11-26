#pragma once

#include "rules/ai_allegiance.hpp"
#include "rules/movement.hpp"
#include <algorithm>
#include <limits>
#include <map>
#include <queue>
#include <tuple>
#include <utility>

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

    const Route &route(int source, int target, bool = false) { return route_impl(source, target, false); }

    const Route &route_attack(int source, int target) { return route_impl(source, target, true); }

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
        const bool direct_ok = !target_occupied || !target_hostile || (1 >= min_range && 1 <= max_range);
        if (direct_ok && !transported &&
            direct_march(source, target, actor_country, cat, mov, horizon, target_occupied, route))
            return route;
        const auto skey = std::tuple{source, actor_country, cat_id, transported ? 1 : 0, mov, horizon};
        auto [cached, inserted] = virtual_searches_.try_emplace(skey);
        if (inserted) {
            const MovementQuery q{actor_country, true, mov * horizon, visible_, MovementVisibilityMode::fog_mask_units};
            cached->second = query_movement(board_, defs_, source, ghost, q);
        }
        return resolve_route_from_search(source, target, actor_country, ghost, mov, horizon, min_range, max_range,
                                         attack_only, target_hostile, cached->second, route);
    }

    int arrival_turns(int source, int target, std::size_t) { return route(source, target, false).turns; }

    bool can_reach(int source_tile, int target_tile, std::size_t definition_index) {
        return arrival_turns(source_tile, target_tile, definition_index) <= max_turns_;
    }

  private:
    int min_land_cost_ = 0;

    const Route &route_impl(int source, int target, bool attack_only) {
        const int horizon = max_turns_;
        const auto [entry, fresh] = routes_.try_emplace({source, target, horizon, attack_only ? 1 : 0});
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
        // O(1) mathematical domain short-circuit (exact: zero behavioral change vs full BFS):
        // unembarked dry land units cannot enter sea tiles; ships cannot enter dry land tiles.
        const bool target_sea = board_.tiles[static_cast<std::size_t>(target)].terrain_id == 1;
        const bool dry_only = category != ArmyCategory::navy && !unit.transported && origin.terrain_id != 1;
        const bool sea_only = category == ArmyCategory::navy;
        if (dry_only && target_sea) {
            if (!target_occupied) return route;
            const int check_r = target_hostile ? std::max(1, max_range) : 1;
            if (check_r <= 2 && !has_active_terrain_within(target, /*want_sea=*/false, check_r)) return route;
        } else if (sea_only && !target_sea) {
            if (!target_occupied) return route;
            const int check_r = target_hostile ? std::max(1, max_range) : 1;
            if (check_r <= 2 && !has_active_terrain_within(target, /*want_sea=*/true, check_r)) return route;
        }
        const bool direct_ok = !target_occupied || !target_hostile || (1 >= min_range && 1 <= max_range);
        if (direct_ok && !unit.commander && !unit.transported &&
            direct_march(source, target, actor_country, category, movement, horizon, target_occupied, route))
            return route;
        // Bounded 1-turn fast path: avoids huge 4-turn ocean/continent flood fills for nearby targets (exact:
        // any valid 1-turn route has minimal possible turns == 1 and preserves endpoint priority order).
        if (horizon > 1 && !outside_march_radius(source, target, category, unit.transported, movement, 1, max_range)) {
            const MovementQuery short_query{actor_country, true, movement, visible_,
                                            MovementVisibilityMode::fog_mask_units};
            auto [scached, sinserted] = searches_.try_emplace({source, 1});
            if (sinserted) scached->second = query_movement(board_, defs_, source, short_query);
            Route one_turn{};
            resolve_route_from_search(source, target, actor_country, unit, movement, 1, min_range, max_range,
                                      attack_only, target_hostile, scached->second, one_turn);
            if (one_turn.turns < 99) {
                route = std::move(one_turn);
                return route;
            }
        }
        const MovementQuery long_query{actor_country, true, movement * horizon, visible_,
                                       MovementVisibilityMode::fog_mask_units};
        auto [cached, inserted] = searches_.try_emplace({source, horizon});
        if (inserted) cached->second = query_movement(board_, defs_, source, long_query);
        return resolve_route_from_search(source, target, actor_country, unit, movement, horizon, min_range, max_range,
                                         attack_only, target_hostile, cached->second, route);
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
        const std::int64_t limit = static_cast<std::int64_t>(std::max(1, movement / cost)) * horizon +
                                   static_cast<std::int64_t>(std::max(2, max_range));
        return static_cast<std::int64_t>(board_.grid.distance(source, target)) > limit;
    }

    // A shortest-hex corridor of minimum-cost legal edges certifies its ETA without a flood fill.
    // Blocked corridors, variable costs and crossings defer to the ordinary movement search.
    bool direct_march(int source, int target, int owner, ArmyCategory cat, int movement, int horizon, bool occupied,
                      Route &route) const {
        const int cost = cat == ArmyCategory::navy       ? 1
                         : cat == ArmyCategory::infantry ? defs_.terrain_movement.at(0)
                                                         : min_land_cost_;
        if (cost <= 0 || cost > movement) return false;
        const int stride = movement / cost;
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

    const Route &resolve_route_from_search(int source, int target, int actor_country, const CombatUnitSnapshot &unit,
                                           int movement, int horizon, int min_range, int max_range, bool attack_only,
                                           bool target_hostile, const MovementSearch &search, Route &route) {
        const auto &origin = board_.tiles[source];
        const auto cat = defs_.armies.at(unit.definition_index).category;
        const bool geography =
            commander_has_skill(defs_, unit, 1) || commander_has_item_function(defs_, unit, 0);
        const bool target_occupied = visible_[target] && board_.tiles[target].unit.has_value();
        const bool require_legal_shot = attack_only && target_hostile;
        auto primary_suitable = [&](int tile) noexcept -> bool {
            if (!target_occupied) return tile == target;
            const int d = board_.grid.distance(tile, target);
            if (require_legal_shot) return d >= min_range && d <= max_range;
            if (target_hostile && min_range > 1) return d >= min_range && d <= max_range;
            return d == 1;
        };
        auto validate_corridor = [&](int ep) -> Route {
            const auto corridor = search.path_to(ep);
            if (corridor.size() < 2) return {};
            // Verify every turn stop with one ordinary movement allowance. This also
            // accounts for rivers, transports, expensive first steps and visibly occupied stops.
            std::vector<int> path{source};
            std::size_t cursor = 0;
            for (int turn = 1; turn <= horizon && cursor + 1 < corridor.size(); ++turn) {
                const int start = corridor[cursor];
                const auto lkey = std::tuple{start, actor_country, static_cast<int>(cat), unit.transported ? 1 : 0,
                                             geography ? 1 : 0, movement};
                auto [lentry, lfresh] = leg_searches_.try_emplace(lkey);
                if (lfresh) {
                    lentry->second = query_movement(
                        board_, defs_, start, unit,
                        {actor_country, true, movement, visible_, MovementVisibilityMode::fog_mask_units});
                }
                const auto &leg = lentry->second;
                auto next = corridor.size() - 1;
                while (next > cursor && std::find(leg.destinations.begin(), leg.destinations.end(), corridor[next]) ==
                                            leg.destinations.end())
                    --next;
                if (next == cursor) return {};
                const auto steps = leg.path_to(corridor[next]);
                path.insert(path.end(), steps.begin() + 1, steps.end());
                cursor = next;
                if (cursor + 1 == corridor.size()) return {turn, std::move(path)};
            }
            return {};
        };

        std::vector<std::pair<int, int>> primary_candidates;
        for (const auto &node : search.nodes) {
            if (visible_[node.tile] && board_.tiles[node.tile].unit) continue;
            if (primary_suitable(node.tile)) {
                primary_candidates.emplace_back(node.remaining, node.tile);
            }
        }
        std::sort(primary_candidates.begin(), primary_candidates.end(), [](const auto &a, const auto &b) {
            return a.first != b.first ? a.first > b.first : a.second < b.second;
        });
        constexpr std::size_t kMaxCorridorChecks = 12;
        for (std::size_t i = 0; i < std::min(primary_candidates.size(), kMaxCorridorChecks); ++i) {
            auto verified = validate_corridor(primary_candidates[i].second);
            if (verified.turns < 99) {
                route = std::move(verified);
                return route;
            }
        }

        if (target_occupied && !require_legal_shot) {
            std::vector<std::pair<int, int>> secondary_candidates;
            for (const auto &node : search.nodes) {
                if (visible_[node.tile] && board_.tiles[node.tile].unit) continue;
                if (board_.grid.distance(node.tile, target) == 2 &&
                    ((target_hostile && max_range >= 2) ||
                     standoff_terrain_passable(node.tile, target, actor_country, cat, unit.transported, geography))) {
                    secondary_candidates.emplace_back(node.remaining, node.tile);
                }
            }
            std::sort(secondary_candidates.begin(), secondary_candidates.end(), [](const auto &a, const auto &b) {
                return a.first != b.first ? a.first > b.first : a.second < b.second;
            });
            for (std::size_t i = 0; i < std::min(secondary_candidates.size(), kMaxCorridorChecks); ++i) {
                auto verified = validate_corridor(secondary_candidates[i].second);
                if (verified.turns < 99) {
                    route = std::move(verified);
                    return route;
                }
            }
        }

        if (unit.transported && origin.terrain_id == 1) {
            // movement.cpp clamps single-turn embarked sea movement to budget=2 even when budget_override > 2.
            // Expand up to horizon exact 1-turn movement legs for embarked transports at sea.
            struct MultiLegNode {
                int tile = -1;
                int turn = 0;
                std::vector<int> path{};
            };
            std::queue<MultiLegNode> q;
            std::map<int, int> best_turn;
            q.push({source, 0, {source}});
            best_turn[source] = 0;
            while (!q.empty()) {
                auto cur = std::move(q.front());
                q.pop();
                if (cur.turn >= horizon) continue;
                const auto leg =
                    query_movement(board_, defs_, cur.tile, unit,
                                   {actor_country, true, movement, visible_, MovementVisibilityMode::fog_mask_units});
                for (int dst : leg.destinations) {
                    const int nt = cur.turn + 1;
                    if (const auto it = best_turn.find(dst); it != best_turn.end() && it->second <= nt) continue;
                    best_turn[dst] = nt;
                    auto steps = leg.path_to(dst);
                    auto full = cur.path;
                    if (!steps.empty()) full.insert(full.end(), steps.begin() + 1, steps.end());
                    if (primary_suitable(dst)) {
                        route = {nt, std::move(full)};
                        return route;
                    }
                    if (nt < horizon) q.push({dst, nt, std::move(full)});
                }
            }
        }
        return route;
    }

    const CombatSnapshot &board_;
    const CombatDefinitions &defs_;
    const std::vector<std::uint8_t> &visible_;
    int max_turns_;
    std::map<std::tuple<int, int, int, int>, Route> routes_;
    std::map<std::pair<int, int>, MovementSearch> searches_;
    std::map<std::tuple<int, int, int, int, int, int, int, int, int, int>, Route> virtual_routes_;
    std::map<std::tuple<int, int, int, int, int, int>, MovementSearch> virtual_searches_;
    std::map<std::tuple<int, int, int, int, int, int>, MovementSearch> leg_searches_;
};

} // namespace ew4::rules::theater_search
