#pragma once

#include "rules/movement.hpp"

namespace ew4::rules {

enum class MovementStatus {
    applied,
    inactive_tile,
    no_unit,
    wrong_country,
    exhausted,
    panic,
    occupied,
    unreachable,
    // Explicit coverage gaps. These results leave the whole position intact;
    // they are not original legality rules and must not be shown as such.
    arrival_rules_required,
    commander_capture_required
};

struct TerritoryChange {
    std::int32_t tile;
    std::optional<std::int32_t> before;
    std::optional<std::int32_t> after;
    bool operator==(const TerritoryChange&) const = default;
};

struct MovementResult {
    MovementStatus status;
    std::vector<std::int32_t> path{};
    std::vector<TerritoryChange> territory_changes{};
    std::vector<std::int32_t> morale_changes{};
    std::optional<std::int32_t> unsupported_tile{};
};

// Validate the ordered ownership index before any mutation. Missing, duplicate
// and stale entries fail, rather than silently rebuilding historical order.
void validate_territory_order(const CombatSnapshot& position);

// Execute a stationary-to-stationary move using the authoritative position.
// Source ownership, movement, panic, occupancy and current reachability are
// rechecked. No caller-supplied path or planning override authorizes an action.
// This currently supports arrival on own territory, including territory gained
// along the route. Final foreign/unowned arrival requires the not-yet-connected
// victory/country/event chain; commander building rewards also remain explicit.
// Animation, undo and country scheduling are separate, not reported complete.
// Malformed definitions/state throw; neither rejection nor exception mutates.
MovementResult execute_movement(CombatSnapshot& position, const CombatDefinitions& definitions,
                                std::int32_t active_country, std::int32_t source,
                                std::int32_t destination);

} // namespace ew4::rules
