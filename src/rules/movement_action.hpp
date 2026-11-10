#pragma once
#include "rules/headquarters.hpp"

#include "rules/movement.hpp"
#include "rules/territory.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/battle_random.hpp"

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
    commander_capture_required
};

struct MovementResult {
    MovementStatus status;
    std::vector<std::int32_t> path{};
    std::vector<TerritoryChange> territory_changes{};
    std::vector<std::int32_t> morale_changes{};
    std::optional<std::int32_t> unsupported_tile{};
    std::vector<std::int32_t> removed_units{};
    std::vector<std::int32_t> consumed_events{};
    std::vector<std::int32_t> dialogue_requests{};
    std::optional<std::int32_t> diplomacy_notice{}; // 0 warning, 1 neutral, 2 warning-neutral, 3 hostile.
    bool battle_ended = false;
    std::optional<std::int32_t> commander_quote{};
};

// Execute a stationary-to-stationary move using the authoritative position.
// Source ownership, movement, panic, occupancy and current reachability are
// rechecked. No caller-supplied path or planning override authorizes an action.
// Country/result/event/RNG/HQ changes commit together. Owned commanders earn
// capture experience and return to reserve when their country is removed.
// Animation, undo and country scheduling are separate, not reported complete.
// Malformed definitions/state throw; neither rejection nor exception mutates.
MovementResult execute_movement(CombatSnapshot& position, const CombatDefinitions& definitions,
                                std::int32_t active_country, std::int32_t source,
                                std::int32_t destination, BattleRulesContext& battle,
                                BattleRandom& random, bool instant = false,
                                HeadquartersState* headquarters = nullptr);

} // namespace ew4::rules
