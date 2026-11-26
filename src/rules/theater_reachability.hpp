#pragma once

#include "rules/movement.hpp"
#include <algorithm>
#include <limits>
#include <map>
#include <queue>
#include <tuple>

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

    const Route &route(int source, int target, bool = false) {
        const int horizon = max_turns_;
        const auto [entry, fresh] = routes_.try_emplace({source, target, horizon});
        auto &route = entry->second;
        if (!fresh || source < 0 || target < 0 || source >= board_.grid.tile_count() ||
            target >= board_.grid.tile_count() || !visible_[source]) {
            return route;
        }
        const auto &origin = board_.tiles[source];
        if (!origin.unit || !origin.force_country()) return route;
        const auto &unit = *origin.unit;
        const int actor_country = *origin.force_country();
        const auto category = defs_.armies.at(unit.definition_index).category;
        const int raw_movement = defs_.armies.at(unit.definition_index).movement;
        if (category == ArmyCategory::fort || raw_movement <= 0) return route;
        const int movement = raw_movement;
        if (outside_march_radius(source, target, category, unit.transported, movement, horizon)) return route;
        const bool target_occupied = visible_[target] && board_.tiles[target].unit.has_value();
        if (source == target || (target_occupied && board_.grid.distance(source, target) == 1)) {
            route = {1, {source}};
            return route;
        }
        if (!unit.commander && !unit.transported &&
            direct_march(source, target, actor_country, category, movement, horizon, target_occupied, route))
            return route;
        const MovementQuery long_query{actor_country, true, movement * horizon, visible_,
                                       MovementVisibilityMode::fog_mask_units};
        auto [cached, inserted] = searches_.try_emplace({source, horizon});
        if (inserted) cached->second = query_movement(board_, defs_, source, long_query);
        return resolve_route_from_search(source, target, actor_country, unit, movement, horizon, cached->second, route);
    }

    const Route &route_virtual(int source, int target, int actor_country, ArmyCategory cat, int movement,
                               bool transported) {
        const int horizon = max_turns_;
        const int cat_id = static_cast<int>(cat);
        const int mov = (cat == ArmyCategory::fort || movement <= 0) ? 0 : movement;
        const auto key = std::tuple{source, target, actor_country, cat_id, transported ? 1 : 0, mov, horizon};
        const auto [entry, fresh] = virtual_routes_.try_emplace(key);
        auto &route = entry->second;
        if (!fresh || mov <= 0 || source < 0 || target < 0 || source >= board_.grid.tile_count() ||
            target >= board_.grid.tile_count() || actor_country < 0 || !board_.countries.contains(actor_country)) {
            return route;
        }
        if (outside_march_radius(source, target, cat, transported, mov, horizon)) return route;
        const bool target_occupied = visible_[target] && board_.tiles[target].unit.has_value();
        if (source == target || (target_occupied && board_.grid.distance(source, target) == 1)) {
            route = {1, {source}};
            return route;
        }
        CombatUnitSnapshot ghost{};
        ghost.definition_index = representative_def_index(cat);
        ghost.movement = mov;
        ghost.transported = transported;
        if (!transported && direct_march(source, target, actor_country, cat, mov, horizon, target_occupied, route))
            return route;
        const auto skey = std::tuple{source, actor_country, cat_id, transported ? 1 : 0, mov, horizon};
        auto [cached, inserted] = virtual_searches_.try_emplace(skey);
        if (inserted) {
            const MovementQuery q{actor_country, true, mov * horizon, visible_, MovementVisibilityMode::fog_mask_units};
            cached->second = query_movement(board_, defs_, source, ghost, q);
        }
        return resolve_route_from_search(source, target, actor_country, ghost, mov, horizon, cached->second, route);
    }

    int arrival_turns(int source, int target, std::size_t) { return route(source, target, false).turns; }

    bool can_reach(int source_tile, int target_tile, std::size_t definition_index) {
        return arrival_turns(source_tile, target_tile, definition_index) <= max_turns_;
    }

  private:
    int min_land_cost_ = 0;

    bool outside_march_radius(int source, int target, ArmyCategory cat, bool transported, int movement,
                              int horizon) const {
        const int cost = cat == ArmyCategory::navy || transported ? 1 : min_land_cost_;
        return cost > 0 && board_.grid.distance(source, target) > std::max(1, movement / cost) * horizon + 2;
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
                                           int movement, int horizon, const MovementSearch &search, Route &route) {
        const auto &origin = board_.tiles[source];
        const bool target_occupied = visible_[target] && board_.tiles[target].unit.has_value();
        int endpoint = -1;
        int best_remaining = std::numeric_limits<int>::min();
        for (const auto &node : search.nodes) {
            if (visible_[node.tile] && board_.tiles[node.tile].unit) continue;
            const bool suitable = target_occupied ? board_.grid.distance(node.tile, target) == 1 : node.tile == target;
            if (suitable && node.remaining > best_remaining) {
                endpoint = node.tile;
                best_remaining = node.remaining;
            }
        }
        if (endpoint < 0 && target_occupied) {
            for (const auto &node : search.nodes) {
                if (visible_[node.tile] && board_.tiles[node.tile].unit) continue;
                if (board_.grid.distance(node.tile, target) == 2 && node.remaining > best_remaining) {
                    endpoint = node.tile;
                    best_remaining = node.remaining;
                }
            }
        }
        if (endpoint < 0 && unit.transported && origin.terrain_id == 1) {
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
                    const bool suitable = target_occupied ? board_.grid.distance(dst, target) == 1 : dst == target;
                    if (suitable) {
                        route = {nt, std::move(full)};
                        return route;
                    }
                    if (nt < horizon) q.push({dst, nt, std::move(full)});
                }
            }
            return route;
        }
        if (endpoint < 0) return route;
        const auto corridor = search.path_to(endpoint);
        // Verify every turn stop with one ordinary movement allowance. This also
        // accounts for rivers, transports, expensive first steps and visibly occupied stops.
        std::vector<int> path{source};
        std::size_t cursor = 0;
        for (int turn = 1; turn <= horizon && cursor + 1 < corridor.size(); ++turn) {
            const int start = corridor[cursor];
            const auto leg =
                query_movement(board_, defs_, start, unit,
                               {actor_country, true, movement, visible_, MovementVisibilityMode::fog_mask_units});
            auto next = corridor.size() - 1;
            while (next > cursor && std::find(leg.destinations.begin(), leg.destinations.end(), corridor[next]) ==
                                        leg.destinations.end())
                --next;
            if (next == cursor) return route;
            const auto steps = leg.path_to(corridor[next]);
            path.insert(path.end(), steps.begin() + 1, steps.end());
            cursor = next;
            if (cursor + 1 == corridor.size()) route = {turn, std::move(path)};
        }
        return route;
    }

    const CombatSnapshot &board_;
    const CombatDefinitions &defs_;
    const std::vector<std::uint8_t> &visible_;
    int max_turns_;
    std::map<std::tuple<int, int, int>, Route> routes_;
    std::map<std::pair<int, int>, MovementSearch> searches_;
    std::map<std::tuple<int, int, int, int, int, int, int>, Route> virtual_routes_;
    std::map<std::tuple<int, int, int, int, int, int>, MovementSearch> virtual_searches_;
};

} // namespace ew4::rules::theater_search
