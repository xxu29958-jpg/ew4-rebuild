#pragma once

#include "rules/battle_random.hpp"
#include "rules/combat_inputs.hpp"

namespace ew4::rules {

std::int32_t commander_strength_bonus(const CombatUnitSnapshot& unit);
std::int32_t construction_supply(const CombatTileSnapshot& tile, const CombatDefinitions& definitions);
// This is the common rest gate, independent of station access, supply
// settlement and any other source of recovery. A submitted wait can set
// the lock after requesting recovery.
inline constexpr bool resting_for_recovery(int cooldown, bool blocked, bool requested) noexcept {
    return requested || (cooldown <= 0 && !blocked);
}

// Facility contribution at a post, before the unit's own eligibility and missing strength.
// A guest keeps its command affiliation when access lapses, but loses station supply.
std::int32_t station_supply(const CombatSnapshot& position, const CombatTileSnapshot& tile,
                            const CombatDefinitions& definitions);
std::int32_t commander_nobility_recovery(std::int32_t rank);
std::int32_t commander_movement_bonus(const CombatUnitSnapshot& unit, const CombatDefinitions& definitions);
// Unit allowance before isolation. A conditional forecast only: a formation
// ending its own theater turn may still lose supply before its next reset.
std::int32_t supplied_movement(const CombatUnitSnapshot& unit, const CombatDefinitions& definitions);
std::int32_t movement_after_isolation(std::int32_t allowance, std::int32_t turns_isolated);
std::int32_t refreshed_movement(const CombatUnitSnapshot& unit, const CombatDefinitions& definitions);
void restore_unit_strength(CombatUnitSnapshot& unit, std::int32_t amount);

struct UnitTurnRefresh {
    bool cooldown_expired;
    bool scheduled_behavior_applied;
};

// Full authoritative unit reset. Cooldown expiry also asks the future renderer
// to reset its pose; rendering is not allowed to own the timer or action state.
UnitTurnRefresh begin_unit_turn(CombatUnitSnapshot& unit, const CombatDefinitions& definitions,
                               const CombatCountrySnapshot& country, std::int32_t round);

// One tile's original end sequence: recovery, unit fire/actions, own morale
// neighborhood, building degradation and ground fire. Country scheduling,
// income, events and victory processing remain outside this operation.
void finish_tile_turn(CombatSnapshot& position, const CombatDefinitions& definitions,
                      std::int32_t tile, BattleRandom& random, std::optional<int> turn_country = {});

} // namespace ew4::rules
