#pragma once
#include "rules/commander_quote.hpp"
#include "rules/platform_random.hpp"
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

// Original map undo retains only this movement's ownership writes. It does not
// rewind RNG, commander experience, attack flags or the entire game snapshot.
// The scene owns this transient opportunity; selecting another action or
// loading a battle retires it. It is not part of the original save payload.
struct MovementUndo {
    std::int32_t country, source, destination;
    std::vector<TerritoryChange> territory_changes;
    std::optional<int> source_guest{};
    std::optional<int> first_departure_sector{};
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
    std::optional<MovementUndo> undo{};
    std::vector<CommanderQuoteRequest> quotes{};
};

// Execute a stationary-to-stationary move using the authoritative position.
// Source ownership, movement, panic, occupancy and current reachability are
// rechecked. No caller-supplied path or planning override authorizes an action.
// Country/result/event/RNG/HQ changes commit together. Owned commanders earn
// capture experience and return to reserve when their country is removed.
// An eligible non-instant human move returns its scene-owned undo opportunity.
// Malformed definitions/state throw; neither rejection nor exception mutates.
MovementResult execute_movement(CombatSnapshot& position, const CombatDefinitions& definitions,
                                std::int32_t active_country, std::int32_t source,
                                std::int32_t destination, BattleRulesContext& battle,
                                BattleRandom& random, PlatformRandom& platform_random, bool instant = false,
                                HeadquartersState* headquarters = nullptr,
                                std::span<const std::uint8_t> visible_path = {});

// Restore the moved unit and recorded owners in original insertion order,
// reset movement from the current definition/commander, then refresh morale at
// destination and source. Reject stale or inconsistent opportunities unchanged.
bool undo_movement(CombatSnapshot& position, const CombatDefinitions& definitions,
                   std::int32_t active_country, const MovementUndo& undo);

} // namespace ew4::rules
