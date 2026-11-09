#pragma once

#include "rules/battle_random.hpp"
#include "rules/combat_inputs.hpp"

namespace ew4::rules {

// Original return means the probability test succeeded. On an empty sea tile
// or a non-naval, non-transported sea occupant it can be true without a write.
bool apply_weapon_fire(CombatTileSnapshot& target, const CombatDefinitions& definitions,
                       std::int32_t weapon, BattleRandom& random);

// Nonlethal reference damage. Used by tile fire and the unit fire consumer.
void apply_fire_damage(CombatUnitSnapshot& unit, std::int32_t intensity);

// Original unit end-turn consumer: fire damage/decay, then movement=0 and
// attack_blocked=true, even when the unit has no active fire.
void finish_unit_fire_and_actions(CombatUnitSnapshot& unit, BattleRandom& random);

// Called after the unit's end-turn fire, and after recovery/neighborhood work.
// Checks building type4 degradation before ground damage and its decay draw.
// This is the fire portion only, not a complete tile/country turn executor.
bool advance_tile_fire(CombatTileSnapshot& tile, BattleRandom& random);

} // namespace ew4::rules
