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
int terrain_plus_delay(int base, int delay) noexcept {
    return static_cast<int>(std::min<std::int64_t>(std::numeric_limits<int>::max(), std::int64_t{base} + delay));
}
std::optional<int> occupant(const CombatTileSnapshot& cell, int tile, const MovementQuery& q, bool theater) {
    for (const auto& change : q.occupancy) if (change.tile == tile) return change.force_country;
    if (!cell.unit) return {};
    if (!cell.country) throw std::invalid_argument("Occupied movement tile has no country");
    return theater ? cell.force_country() : cell.country;
}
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
    const bool can_see_unit = query.visible.empty() ||
                              query.visibility_mode != MovementVisibilityMode::fog_mask_units ||
                              query.visible[static_cast<std::size_t>(destination)] > 0;
    if (query.check_units && can_see_unit) {
        const bool theater = uses_theater_diplomacy(position);
        if (const auto force = occupant(tile, destination, query, theater)) {
            const bool may_pass = theater ? countries_can_pass(position, active_country, *force)
                                          : position.countries.at(*force).relationship_group == active_group;
            if (!may_pass) return -1;
        }
    }
    if (uses_theater_diplomacy(position) && (!sea(tile) || tile.construction) && tile.country) {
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
    const int fort_delay = can_see_unit ? fortification_movement_penalty(position, destination, active_country, category) : 0;
    if (category == ArmyCategory::infantry || geography) return terrain_plus_delay(definitions.terrain_movement.at(0), fort_delay);
    return terrain_plus_delay(tile.movement_cost, fort_delay);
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
    const bool has_country = query.active_country.has_value();
    const int active_country = has_country ? *query.active_country : -1;
    const int active_group = has_country ? position.countries.at(active_country).relationship_group : 0;
    const bool theater_dip = uses_theater_diplomacy(position);
    const int inf_move_cost = definitions.terrain_movement.at(0);
    const bool fog_mask = !query.visible.empty() && query.visibility_mode == MovementVisibilityMode::fog_mask_units;
    const bool restrict_vis =
        !query.visible.empty() && query.visibility_mode == MovementVisibilityMode::restrict_to_visible;
    // Fast per-country pass/hostile cache so inner BFS loop avoids O(log C) map lookups per hex edge.
    int max_cid = 0;
    for (const auto& [cid, nat] : position.countries) {
        (void)nat;
        if (cid > max_cid) max_cid = cid;
    }
    std::vector<std::uint8_t> can_stack_cache(static_cast<std::size_t>(max_cid + 1), 0);
    std::vector<std::uint8_t> can_enter_cache(static_cast<std::size_t>(max_cid + 1), 0);
    if (has_country) {
        for (const auto& [cid, nat] : position.countries) {
            if (cid < 0) continue;
            const std::size_t idx = static_cast<std::size_t>(cid);
            if (theater_dip) {
                const bool pass = countries_can_pass(position, active_country, cid);
                can_stack_cache[idx] = pass ? 1 : 0;
                can_enter_cache[idx] = (pass || countries_hostile(position, active_country, cid)) ? 1 : 0;
            } else {
                can_stack_cache[idx] = (nat.relationship_group == active_group) ? 1 : 0;
                can_enter_cache[idx] = 1;
            }
        }
    }
    const auto fast_entry_cost = [&](int destination, int entry_direction) -> std::int32_t {
        if (!has_country) return -1;
        const auto& tile = position.tiles[static_cast<std::size_t>(destination)];
        const bool can_see_unit = !fog_mask || query.visible[static_cast<std::size_t>(destination)] > 0;
        if (const auto owner = query.check_units && can_see_unit ? occupant(tile, destination, query, theater_dip) : std::nullopt) {
            const int fc = *owner;
            if (fc < 0 || static_cast<std::size_t>(fc) >= can_stack_cache.size() ||
                !can_stack_cache[static_cast<std::size_t>(fc)]) {
                return -1;
            }
        }
        if (theater_dip && (!sea(tile) || tile.construction) && tile.country) {
            const int tc = *tile.country;
            if (tc < 0 || static_cast<std::size_t>(tc) >= can_enter_cache.size() ||
                !can_enter_cache[static_cast<std::size_t>(tc)]) {
                return -1;
            }
        }
        if (sea(tile)) {
            if (edge_set(tile.sea_blocked_edges, entry_direction)) return -1;
            return category == ArmyCategory::navy || unit.transported ? 1 : -1;
        }
        if (category == ArmyCategory::navy) return -1;
        const int fort_delay = can_see_unit && tile.installation ? fortification_movement_penalty(position, destination, active_country, category) : 0;
        if (category == ArmyCategory::infantry || geography) return terrain_plus_delay(inf_move_cost, fort_delay);
        return terrain_plus_delay(tile.movement_cost, fort_delay);
    };
    result.nodes.push_back({source, -1, -1, budget});
    constexpr std::size_t capacity = 4000;
    thread_local std::vector<std::uint32_t> tile_stamp;
    thread_local std::vector<int> index_by_tile;
    thread_local std::uint32_t current_stamp = 0;
    if (tile_stamp.size() < position.tiles.size()) {
        tile_stamp.assign(position.tiles.size(), 0);
        index_by_tile.resize(position.tiles.size(), -1);
        current_stamp = 0;
    }
    if (++current_stamp == 0) {
        std::fill(tile_stamp.begin(), tile_stamp.end(), 0);
        current_stamp = 1;
    }
    tile_stamp[static_cast<std::size_t>(source)] = current_stamp;
    index_by_tile[static_cast<std::size_t>(source)] = 0;
    for (std::size_t current = 0; current < result.nodes.size(); ++current) {
        // Copy: appending nodes can reallocate the vector.
        const auto node = result.nodes[current];
        const auto neighbors = position.grid.neighbors(node.tile);
        const bool node_sea = sea(position.tiles[static_cast<std::size_t>(node.tile)]);
        for (int direction = 0; direction < 6; ++direction) {
            const int target = neighbors[static_cast<std::size_t>(direction)];
            if (target < 0 || (restrict_vis && !query.visible[static_cast<std::size_t>(target)])) continue;
            const bool seen = (tile_stamp[static_cast<std::size_t>(target)] == current_stamp);
            const int existing = seen ? index_by_tile[static_cast<std::size_t>(target)] : -1;
            // Positive-budget forecast edges never add movement. Preserve original
            // discovery semantics for authoritative queries, including negative budgets.
            if (fog_mask && budget > 0 && existing >= 0 &&
                (static_cast<std::size_t>(existing) <= current || result.nodes[existing].remaining >= node.remaining)) continue;
            const auto& tile = position.tiles[static_cast<std::size_t>(target)];
            if (!tile.active) continue;
            const int entry = (direction + 3) % 6;
            int cost = fast_entry_cost(target, entry);
            if (cost < 0) continue;
            if (unit.transported) {
                if (node_sea != sea(tile)) cost = budget;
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
            const MovementNode candidate{target, node.tile, static_cast<int>(current), static_cast<int>(remaining)};
            if (existing >= 0) {
                if (static_cast<std::size_t>(existing) > current && result.nodes[static_cast<std::size_t>(existing)].remaining < remaining) {
                    result.nodes[static_cast<std::size_t>(existing)] = candidate;
                }
            } else if (result.nodes.size() < capacity) {
                tile_stamp[static_cast<std::size_t>(target)] = current_stamp;
                index_by_tile[static_cast<std::size_t>(target)] = static_cast<int>(result.nodes.size());
                result.nodes.push_back(candidate);
            } else {
                result.capacity_reached = true;
            }
        }
    }
    for (std::size_t index = 1; index < result.nodes.size(); ++index) {
        const auto id = result.nodes[index].tile;
        const bool see_unit = query.visible.empty() ||
                              query.visibility_mode != MovementVisibilityMode::fog_mask_units ||
                              query.visible[static_cast<std::size_t>(id)] > 0;
        if (!query.check_units || !see_unit || !occupant(position.tiles.at(static_cast<std::size_t>(id)), id, query, theater_dip))
            result.destinations.push_back(id);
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
