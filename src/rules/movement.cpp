#include "rules/movement.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/fortification_mechanics.hpp"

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
bool edge_set(std::uint8_t mask, int direction) { return (mask & (1U << direction)) != 0; }
bool sea(const CombatTileSnapshot& tile) { return tile.terrain_id == 1; }
}

std::int32_t movement_entry_cost(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                 std::int32_t destination, std::int32_t entry_direction,
                                 ArmyCategory category, bool transported, bool geography,
                                 const MovementQuery& query) {
    const auto& tile = checked_tile(position, destination);
    if (entry_direction < 0 || entry_direction > 5) throw std::invalid_argument("Invalid entry direction");
    if (category < ArmyCategory::infantry || category > ArmyCategory::fort) throw std::invalid_argument("Invalid army category");
    if (!query.active_country) return -1;
    const int active_country = *query.active_country;
    const int active_group = position.countries.at(active_country).relationship_group;
    if (query.check_units && tile.unit) {
        // Current supported position loader binds units to their tile country.
        // Independent unit allegiance writers remain outside this component.
        if (!tile.country) throw std::invalid_argument("Occupied movement tile has no country");
        const bool can_stack = uses_theater_diplomacy(position)
                                   ? countries_can_pass(position, active_country, *tile.force_country())
                                   : (position.countries.at(*tile.country).relationship_group == active_group);
        if (!can_stack) return -1;
    }
    if (uses_theater_diplomacy(position) && tile.country && (!sea(tile) || tile.construction)) {
        // Under explicit theater diplomacy, neutral/truce territory cannot be marched into
        // unless war has been declared or military access/alliance permits passage.
        if (!countries_can_pass(position, active_country, *tile.country) &&
            !countries_hostile(position, active_country, *tile.country)) {
            return -1;
        }
    }
    if (sea(tile)) {
        if (edge_set(tile.sea_blocked_edges, entry_direction)) return -1;
        return category == ArmyCategory::navy || transported ? 1 : -1;
    }
    if (category == ArmyCategory::navy) return -1;
    const int fort_delay = fortification_movement_penalty(position, destination, active_country, category);
    if (category == ArmyCategory::infantry || geography) return definitions.terrain_movement.at(0) + fort_delay;
    return tile.movement_cost + fort_delay;
}

MovementSearch query_movement(const CombatSnapshot& position, const CombatDefinitions& definitions,
                              std::int32_t source, const MovementQuery& query) {
    const auto& origin = checked_tile(position, source);
    if (!origin.unit) return {};
    return query_movement(position,definitions,source,*origin.unit,query);
}

MovementSearch query_movement(const CombatSnapshot& position, const CombatDefinitions& definitions,
                              std::int32_t source, const CombatUnitSnapshot& unit, const MovementQuery& query) {
    const auto& origin = checked_tile(position, source);
    MovementSearch result;
    const auto category = definitions.armies.at(unit.definition_index).category;
    const bool geography = commander_has_skill(definitions, unit, 1)
                           || commander_has_item_function(definitions, unit, 0);
    int budget = query.budget_override > 0 ? query.budget_override : unit.movement;
    if (unit.transported && sea(origin)) budget = 2;
    result.nodes.push_back({source, -1, -1, budget});
    constexpr std::size_t capacity = 4000;
    std::vector<int> index_by_tile(position.tiles.size(), -1);
    index_by_tile[static_cast<std::size_t>(source)] = 0;
    for (std::size_t current = 0; current < result.nodes.size(); ++current) {
        // Copy: appending nodes can reallocate the vector.
        const auto node = result.nodes[current];
        const auto neighbors = position.grid.neighbors(node.tile);
        for (int direction = 0; direction < 6; ++direction) {
            const int target = neighbors[static_cast<std::size_t>(direction)];
            if (target < 0 || (!query.visible.empty() && !query.visible[target])) continue;
            const auto& tile = position.tiles.at(static_cast<std::size_t>(target));
            if (!tile.active) continue;
            const int entry = (direction + 3) % 6;
            int cost = movement_entry_cost(position, definitions, target, entry, category, unit.transported, geography, query);
            if (cost < 0) continue;
            if (unit.transported) {
                if (sea(position.tiles.at(static_cast<std::size_t>(node.tile))) != sea(tile)) cost = budget;
            }
            if (edge_set(tile.river_edges, entry)) {
                const auto bridges = static_cast<std::uint8_t>(tile.bridge_edges[0] | tile.bridge_edges[1] | tile.bridge_edges[2]);
                if (!edge_set(bridges, entry)) cost = budget;
            }
            if (cost > node.remaining && (node.remaining <= 0 || current != 0)) continue;
            const auto remaining = std::int64_t{node.remaining} - cost;
            if (remaining < std::numeric_limits<int>::min() || remaining > std::numeric_limits<int>::max()) {
                throw std::invalid_argument("Movement budget overflow");
            }
            const int existing = index_by_tile[static_cast<std::size_t>(target)];
            const MovementNode candidate{target, node.tile, static_cast<int>(current), static_cast<int>(remaining)};
            if (existing >= 0) {
                if (static_cast<std::size_t>(existing) > current && result.nodes[static_cast<std::size_t>(existing)].remaining < remaining) {
                    result.nodes[static_cast<std::size_t>(existing)] = candidate;
                }
            } else if (result.nodes.size() < capacity) {
                index_by_tile[static_cast<std::size_t>(target)] = static_cast<int>(result.nodes.size());
                result.nodes.push_back(candidate);
            } else {
                result.capacity_reached = true;
            }
        }
    }
    for (std::size_t index = 1; index < result.nodes.size(); ++index) {
        const auto id = result.nodes[index].tile;
        if (!query.check_units || !position.tiles.at(static_cast<std::size_t>(id)).unit) result.destinations.push_back(id);
    }
    return result;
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
