#include "rules/movement_action.hpp"
#include "rules/morale.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

namespace ew4::rules {
namespace {
bool sea(const CombatTileSnapshot& tile) { return tile.terrain_id == 1; }

bool expansion_allowed(const CombatTileSnapshot& tile) {
    return tile.active && !sea(tile) && !tile.unit && tile.objective == 0
           && (!tile.construction || tile.construction->type == 4);
}

void change_owner(CombatSnapshot& position, int id, std::optional<int> owner,
                  std::vector<TerritoryChange>& changes) {
    auto& tile = position.tiles.at(static_cast<std::size_t>(id));
    if (tile.country == owner) return;
    changes.push_back({id, tile.country, owner});
    if (tile.country) std::erase(position.countries.at(*tile.country).territory_order, id);
    tile.country = owner;
    if (owner) position.countries.at(*owner).territory_order.push_back(id);
}
}

void validate_territory_order(const CombatSnapshot& position) {
    if (position.tiles.size() != static_cast<std::size_t>(position.grid.tile_count())) {
        throw std::invalid_argument("Territory index requires a complete grid");
    }
    std::vector<bool> seen(position.tiles.size(), false);
    for (const auto& [country, state] : position.countries) {
        for (const int id : state.territory_order) {
            position.grid.require_tile(id);
            const auto index = static_cast<std::size_t>(id);
            if (seen[index] || position.tiles[index].country != country) {
                throw std::invalid_argument("Duplicate or stale territory index at tile " + std::to_string(id));
            }
            seen[index] = true;
        }
    }
    for (std::size_t id = 0; id < position.tiles.size(); ++id) {
        const auto& tile = position.tiles[id];
        if (tile.country && !seen[id]) {
            throw std::invalid_argument("Missing territory index at tile " + std::to_string(id));
        }
        if (tile.unit && !tile.country) {
            throw std::invalid_argument("Stationary unit without country at tile " + std::to_string(id));
        }
    }
}

MovementResult execute_movement(CombatSnapshot& position, const CombatDefinitions& definitions,
                                int active_country, int source, int destination) {
    validate_territory_order(position);
    position.grid.require_tile(source);
    position.grid.require_tile(destination);
    if (!position.countries.contains(active_country)) throw std::invalid_argument("Unknown active country");
    const auto& origin = position.tiles.at(static_cast<std::size_t>(source));
    const auto& target = position.tiles.at(static_cast<std::size_t>(destination));
    if (!origin.active || !target.active) return {MovementStatus::inactive_tile};
    if (!origin.unit) return {MovementStatus::no_unit};
    if (origin.country != active_country) return {MovementStatus::wrong_country};
    if (origin.unit->movement <= 0) return {MovementStatus::exhausted};
    if (origin.unit->morale == -3) return {MovementStatus::panic};
    if (target.unit) return {MovementStatus::occupied};
    const auto search = query_movement(position, definitions, source, {active_country, true, -1});
    const auto path = search.path_to(destination);
    if (path.empty()) return {MovementStatus::unreachable};

    // Stage the entire transition: unresolved arrival effects or invalid
    // downstream definitions must never leave a moved unit/half-owned route.
    CombatSnapshot next = position;
    MovementResult result{MovementStatus::applied, path};
    auto moving = std::move(*next.tiles.at(static_cast<std::size_t>(source)).unit);
    auto& departure = next.tiles.at(static_cast<std::size_t>(source));
    departure.unit.reset();
    if (sea(departure) && !departure.construction) {
        change_owner(next, source, {}, result.territory_changes);
    }
    result.morale_changes = update_neighbor_morale(next, definitions, source);
    for (std::size_t step = 1; step + 1 < path.size(); ++step) {
        const int intermediate = path[step];
        if (sea(next.tiles.at(static_cast<std::size_t>(intermediate)))) continue;
        // Original visits the intermediate tile first, then directions 0..5.
        // Destination can therefore become owned before the arrival consumer.
        std::vector<int> candidates{intermediate};
        for (const int id : next.grid.neighbors(intermediate)) if (id >= 0) candidates.push_back(id);
        for (const int id : candidates) {
            const auto& tile = next.tiles.at(static_cast<std::size_t>(id));
            if (!expansion_allowed(tile) || tile.country == active_country) continue;
            if (moving.commander && tile.construction) {
                return {MovementStatus::commander_capture_required, path, {}, {}, id};
            }
            change_owner(next, id, active_country, result.territory_changes);
        }
    }
    auto& arrival = next.tiles.at(static_cast<std::size_t>(destination));
    if (arrival.country != active_country) {
        return {MovementStatus::arrival_rules_required, path, {}, {}, destination};
    }
    moving.movement = 0;
    arrival.unit = std::move(moving);
    const auto arrival_morale = update_neighbor_morale(next, definitions, destination);
    result.morale_changes.insert(result.morale_changes.end(), arrival_morale.begin(), arrival_morale.end());
    validate_territory_order(next);
    position = std::move(next);
    return result;
}
} // namespace ew4::rules
