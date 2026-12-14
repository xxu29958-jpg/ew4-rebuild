#pragma once

#include "rules/combat_inputs.hpp"

#include <span>

namespace ew4::rules {

// Terrain only. A route still has to satisfy edge, movement, occupancy and access checks.
// Keep transport-dependent entry distinct from a surface this formation can never enter.
enum class TerrainEntry : std::uint8_t { direct, requires_transport, blocked };

constexpr TerrainEntry terrain_entry(ArmyCategory category, bool sea) noexcept {
    if (category == ArmyCategory::navy) return sea ? TerrainEntry::direct : TerrainEntry::blocked;
    return sea ? TerrainEntry::requires_transport : TerrainEntry::direct;
}

constexpr bool permits_terrain_entry(ArmyCategory category, bool transported, bool sea) noexcept {
    const auto entry = terrain_entry(category, sea);
    return entry == TerrainEntry::direct || (entry == TerrainEntry::requires_transport && transported);
}

enum class MovementVisibilityMode : std::uint8_t {
    unrestricted = 0,        // Classic mode & authoritative execute_movement
    restrict_to_visible = 1, // 1-turn executable AI moves: cannot step into !visible[t]
    fog_mask_units = 2       // Multi-turn planning corridors: traverse public terrain/borders through fog,
                             // inspect tile.unit ONLY when visible[t] > 0
};

// A forecast may override only the occupied tiles of its explicitly named movers.
struct MovementOccupancy { int tile; std::optional<int> force_country; };
struct MovementQuery {
    // Original cost lookup uses the currently scheduled country, not the
    // source unit's country. Callers must supply that scheduler fact.
    std::optional<std::int32_t> active_country;
    bool check_units = true;
    std::int32_t budget_override = -1; // Only a positive value overrides.
    // A supplied mask covers the entire grid. With no mask, classic and
    // default settlement queries are unrestricted. An explicit theater
    // fog_mask_units query without a mask can only price public terrain.
    std::span<const std::uint8_t> visible{};
    MovementVisibilityMode visibility_mode = MovementVisibilityMode::restrict_to_visible;
    std::span<const MovementOccupancy> occupancy{};
};

struct MovementNode {
    std::int32_t tile;
    std::int32_t from;
    std::int32_t parent;
    std::int32_t remaining;
    bool operator==(const MovementNode&) const = default;
};

struct MovementSearch {
    // Original discovery order, including source. Processed nodes are not
    // reopened; this deliberately does not promise an optimal shortest path.
    std::vector<MovementNode> nodes;
    std::vector<std::int32_t> destinations;
    // Explicit diagnostic for the original 4,000-node capacity.
    bool capacity_reached = false;
    std::vector<std::int32_t> path_to(std::int32_t destination) const;
};

// Raw original planning query. Does not authorize a player's command or test
// morale, positive movement, country ownership, or UI/animation busy state.
// Friendly units may be crossed. check_units excludes occupied destinations.
// Reading a live mover requires an observed source.
MovementSearch query_movement(const CombatSnapshot& position, const CombatDefinitions& definitions,
                              std::int32_t source, const MovementQuery& query);
// A supplied formation may forecast from an unseen origin without reading its occupant.
MovementSearch query_movement(const CombatSnapshot& position, const CombatDefinitions& definitions,
                              std::int32_t source, const CombatUnitSnapshot& unit, const MovementQuery& query);

// Original tile entry cost; -1 means blocked. entry_direction is the edge on
// the destination, opposite the direction travelled from its predecessor.
std::int32_t movement_entry_cost(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                 std::int32_t destination, std::int32_t entry_direction,
                                 ArmyCategory category, bool transported, bool geography,
                                 const MovementQuery& query);

} // namespace ew4::rules
