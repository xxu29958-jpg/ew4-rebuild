#include "rules/movement.hpp"
#include "rules/movement_access.hpp"
#include "algorithms/itinerary.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace ew4::rules {
namespace {
const CombatTileSnapshot& checked_tile(const CombatSnapshot& position, int id) {
    position.grid.require_tile(id);
    if (position.tiles.size() != static_cast<std::size_t>(position.grid.tile_count())) {
        throw std::invalid_argument("Movement requires a complete grid");
    }
    return position.tiles.at(static_cast<std::size_t>(id));
}
}

std::int32_t movement_entry_cost(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                 std::int32_t destination, std::int32_t entry_direction,
                                 ArmyCategory category, bool transported, bool geography,
                                 const MovementQuery& query) {
    checked_tile(position, destination);
    movement_detail::check_query(position, query);
    if (entry_direction < 0 || entry_direction > 5) throw std::invalid_argument("Invalid entry direction");
    if (category < ArmyCategory::infantry || category > ArmyCategory::fort) throw std::invalid_argument("Invalid army category");
    if (!query.active_country) return -1;
    const int actor = *query.active_country;
    const int group = position.countries.at(actor).relationship_group;
    const bool theater = uses_theater_diplomacy(position);
    return movement_detail::entry(position, query, destination, entry_direction, category, transported, geography,
        theater, false, [&](int other, bool territory) {
            if (!theater) return position.countries.at(other).relationship_group == group;
            return countries_can_pass(position, actor, other) || (territory && countries_hostile(position, actor, other));
        }, [&] { return definitions.terrain_movement.at(0); });
}

bool movement_detail::expand(const CombatSnapshot& board, int source, int budget, const Access& access,
                             std::vector<MovementNode>& nodes) {
    const auto& q = access.query;
    const bool restrict_vis = !q.visible.empty() && q.visibility_mode == MovementVisibilityMode::restrict_to_visible;
    const bool monotone = budget > 0 && !q.visible.empty() && q.visibility_mode == MovementVisibilityMode::fog_mask_units;
    thread_local algorithms::OrderedLeg traversal;
    return traversal.run(board.grid.tile_count(), source, budget, search_capacity, monotone, nodes,
        [](const MovementNode& n) { return algorithms::LegLabel{n.tile, n.parent, n.remaining}; },
        [](algorithms::LegLabel v, int from) { return MovementNode{v.vertex, from, v.parent, v.remaining}; },
        [&](algorithms::LegLabel current, bool first, auto emit) {
            const auto neighbors = board.grid.neighbors(current.vertex);
            const bool origin_sea = sea(board.tiles[static_cast<std::size_t>(current.vertex)]);
            for (int dir = 0; dir < 6; ++dir) {
                const int target = neighbors[static_cast<std::size_t>(dir)];
                if (target < 0 || (restrict_vis && !q.visible[static_cast<std::size_t>(target)])) continue;
                emit(target, [&]() -> std::optional<int> {
                    const auto& tile = board.tiles[static_cast<std::size_t>(target)];
                    if (!tile.active) return {};
                    const int edge = (dir + 3) % 6;
                    const MovementStep step{budget, current.remaining, first};
                    const auto left = step.enter(access.cost(board, target, edge), edge, tile.river_edges,
                        tile.bridge_edges[0] | tile.bridge_edges[1] | tile.bridge_edges[2],
                        access.transported && origin_sea != sea(tile));
                    if (!left) return {};
                    if (*left < std::numeric_limits<int>::min() || *left > std::numeric_limits<int>::max()) {
                        if (access.forecast) return {};
                        throw std::invalid_argument("Movement budget overflow");
                    }
                    return static_cast<int>(*left);
                });
            }
        });
}

namespace {
MovementSearch find_march(const CombatSnapshot& position, const CombatDefinitions& definitions,
                          int source, const CombatUnitSnapshot* unit, const MovementQuery& query) {
    const auto& origin = checked_tile(position, source);
    movement_detail::check_query(position, query);
    if (!unit) {
        if (!movement_detail::observes(position, query, source) || !origin.unit) return {};
        unit = &*origin.unit;
    }
    MovementSearch result;
    const movement_detail::Access access(position, definitions, *unit, query, false);
    const int budget = access.allowance(position, source, query.budget_override > 0 ? query.budget_override : unit->movement);
    result.capacity_reached = movement_detail::expand(position, source, budget, access, result.nodes);
    for (std::size_t i = 1; i < result.nodes.size(); ++i) {
        const int id = result.nodes[i].tile;
        if (access.can_stop(position, id)) result.destinations.push_back(id);
    }
    return result;
}
} // namespace

MovementSearch query_movement(const CombatSnapshot& position, const CombatDefinitions& definitions,
                              std::int32_t source, const MovementQuery& query) {
    return find_march(position, definitions, source, nullptr, query);
}

MovementSearch query_movement(const CombatSnapshot& position, const CombatDefinitions& definitions,
                              std::int32_t source, const CombatUnitSnapshot& unit, const MovementQuery& query) {
    return find_march(position, definitions, source, &unit, query);
}

std::vector<std::int32_t> MovementSearch::path_to(std::int32_t destination) const {
    const auto found = std::find_if(nodes.begin() + std::min<std::size_t>(1, nodes.size()), nodes.end(),
                                    [destination](const auto& node) { return node.tile == destination; });
    if (found == nodes.end()) return {};
    auto index = static_cast<std::size_t>(found - nodes.begin());
    std::vector<std::int32_t> result;
    for (;;) {
        const auto& node = nodes.at(index);
        result.push_back(node.tile);
        if (node.parent < 0) break;
        if (static_cast<std::size_t>(node.parent) >= index) throw std::invalid_argument("Invalid movement parent chain");
        index = static_cast<std::size_t>(node.parent);
    }
    std::reverse(result.begin(), result.end());
    return result;
}
} // namespace ew4::rules
