#pragma once

#include "rules/ai_allegiance.hpp"
#include "rules/fortification_mechanics.hpp"
#include "rules/movement.hpp"
#include "rules/movement_access.hpp"
#include "algorithms/itinerary.hpp"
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
        movement_detail::require_view(board_, visible_);
        min_land_cost_ = std::max(0, defs.terrain_movement.at(0));
        for (const auto &tile : board.tiles)
            if (tile.active && tile.terrain_id != 1) min_land_cost_ = std::min(min_land_cost_, tile.movement_cost);
    }

    struct Route {
        int turns = 99;
        std::vector<int> tiles{};
    };

    struct Approach {
        int corridor_chokepoint_score = 0;
        int approach_width = 0;
        bool operator==(const Approach&) const = default;
    };

    // Terrain and visibility are fixed for the lifetime of this search.
    // The origin and objective may change independently between orders.
    Approach approach(int country, int origin, int target);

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
        return beyond_march_radius(source, target, max_turns_);
    }

    // A deadline can be shorter than this cache's ordinary search horizon.
    // This is a geometric exclusion, never a claim that the route exists.
    bool beyond_march_radius(int source, int target, int turns) const {
        if (turns <= 0) return false;
        if (source < 0 || target < 0 || source >= board_.grid.tile_count() || target >= board_.grid.tile_count() ||
            !visible_[source]) return false;
        const auto &origin = board_.tiles[source];
        if (!origin.unit || !origin.force_country()) return false;
        const auto &army = defs_.armies.at(origin.unit->definition_index);
        return army.category != ArmyCategory::fort && army.movement > 0 &&
               outside_march_radius(source, target, army.category, origin.unit->transported, army.movement,
                                    turns, army.maximum_range);
    }

    // An adjacent staging hex may be usable for a local order but insufficient
    // to commit reinforcement strength to another front.
    int reserve_arrival_turns(int source, int target);

    bool can_send_reserve(int source, int target) {
        const int eta = reserve_arrival_turns(source, target);
        return eta < 99 && eta <= max_turns_;
    }

  private:
    struct MultiTurnSearch {
        movement_detail::Access access;
        algorithms::PeriodPaths paths;
    };

    int min_land_cost_ = 0;
    static constexpr int uniform_radius = 36;
    static_assert(1 + 3 * uniform_radius * (uniform_radius + 1) < movement_detail::search_capacity);
    static_assert(1 + 3 * (uniform_radius + 1) * (uniform_radius + 2) >= movement_detail::search_capacity);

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

    // The map can certify a uniform-cost traversal only while a full one-turn
    // hex ball fits the original node capacity. Any exceptional edge falls back
    // to the exact movement query from a clean root.
    MultiTurnSearch init_multiturn_search(int source, int actor_country, const CombatUnitSnapshot &unit, int movement,
                                          int horizon) const {
        MultiTurnSearch out;
        if (source < 0 || static_cast<std::size_t>(source) >= board_.tiles.size() || movement <= 0 || horizon <= 0 ||
            defs_.armies.at(unit.definition_index).category == ArmyCategory::fort) return out;
        const MovementQuery q{actor_country, true, movement, visible_, MovementVisibilityMode::fog_mask_units};
        out.access = movement_detail::Access(board_, defs_, unit, q, true);
        out.paths.reset(source, movement, horizon);
        const auto &access = out.access;
        const int minimum = access.category == ArmyCategory::navy ? 1 :
            (access.category == ArmyCategory::infantry || access.geography ? access.basic_cost : min_land_cost_);
        if (access.transported || minimum <= 0 || minimum > movement || movement / minimum > uniform_radius) return out;
        thread_local algorithms::PeriodPaths::Workspace work;
        out.paths.uniform(work, board_.grid.tile_count(), minimum,
            [&](int from, auto emit) {
                const auto neighbors = board_.grid.neighbors(from);
                for (int dir = 0; dir < 6; ++dir) {
                    const int v = neighbors[static_cast<std::size_t>(dir)];
                    if (v < 0) continue;
                    emit(v, [&]() -> algorithms::ArcCost {
                        const auto &cell = board_.tiles[static_cast<std::size_t>(v)];
                        if (!cell.active) return {};
                        const int edge = (dir + 3) % 6;
                        const int bridges = cell.bridge_edges[0] | cell.bridge_edges[1] | cell.bridge_edges[2];
                        const bool crossing = (cell.river_edges & ~bridges & (1 << edge)) != 0;
                        return {access.cost(board_, v, edge), crossing};
                    });
                }
            }, [&](int v) { return access.can_stop(board_, v); });
        return out;
    }

    void expand_one_turn(MultiTurnSearch &s) const {
        s.paths.advance([&](int origin) -> const std::vector<MovementNode>& {
            thread_local std::vector<MovementNode> leg;
            const int budget = s.access.allowance(board_, origin, s.access.query.budget_override);
            movement_detail::expand(board_, origin, budget, s.access, leg);
            return leg;
        }, [](const MovementNode& n) { return algorithms::LegLabel{n.tile, n.parent, n.remaining}; },
           [&](int v) { return s.access.can_stop(board_, v); });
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
        if (stride > uniform_radius) return false;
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

        const auto &paths = search.paths;
        auto primary = [&] {
            if (target_occupied) return paths.best(primary_suitable);
            const int index = paths.index(target);
            return index > 0 ? index : -1;
        };
        int best = primary();
        while (best < 0 && paths.pending()) {
            expand_one_turn(search);
            best = primary();
        }
        if (best < 0 && target_occupied && !require_legal_shot) {
            best = paths.best([&](int tile) {
                return board_.grid.distance(tile, target) == 2 &&
                       ((target_hostile && max_range >= 2) ||
                        standoff_terrain_passable(tile, target, actor_country, cat, unit.transported, geography));
            });
        }
        if (best >= 0) route = {paths.label(best).period, paths.path(best)};
        return route;
    }

    const CombatSnapshot &board_;
    const CombatDefinitions &defs_;
    const std::vector<std::uint8_t> &visible_;
    int max_turns_;
    struct ApproachEntry {
        int country, origin, target;
        Approach value;
    };
    std::vector<ApproachEntry> approaches_;
    std::map<std::tuple<int, int, int, int>, Route> routes_;
    std::map<int, bool> can_move_or_fire_;
    std::map<std::pair<int, int>, MultiTurnSearch> searches_;
    std::map<std::tuple<int, int, int, int, int, int, int, int, int, int>, Route> virtual_routes_;
    std::map<std::tuple<int, int, int, int, int, int>, MultiTurnSearch> virtual_searches_;
};

} // namespace ew4::rules::theater_search
