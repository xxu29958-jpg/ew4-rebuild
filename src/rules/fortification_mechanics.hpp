#pragma once

#include "rules/combat_inputs.hpp"

#include <cstdint>
#include <optional>

namespace ew4::rules {

// installation 0 = trench (战壕), 1 = palisade (栅栏), 2 = bunker/gun-pit (掩体).
bool is_trench_or_bunker(std::optional<int> installation);

// 6-bit mask (bit d = direction 0..5 matching HexGrid::neighbors) of adjacent friendly 0/2 trenches.
std::uint8_t compute_trench_bitmask(const CombatSnapshot& position, int tile_id);

// True when tile hosts an active trench/bunker (>=30 durability) connected to >=2 friendly trenches.
bool is_connected_trench_line(const CombatSnapshot& position, int tile_id);

// Authoritative defense reduction (replaces flat installation penalty under dynamic_battlefield).
float fortification_defense_reduction(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                      int target_tile, ArmyCategory attacker_category);

// Damage multiplier applied to enemy melee assault into intact/damaged trench works.
float fortification_assault_multiplier(const CombatSnapshot& position, int from_tile, int to_tile,
                                       ArmyCategory attacker_category,
                                       const TileRelocation* reloc = nullptr);

// Extra movement cost imposed on hostile land units entering defended fortification hexes.
int fortification_movement_penalty(const CombatSnapshot& position, int destination_tile, int moving_country,
                                   ArmyCategory category);

// Combat degradation from artillery bombardment, sapper engineering, or close assault.
void apply_fortification_combat_wear(CombatTileSnapshot& tile, const CombatUnitSnapshot* attacker,
                                     const CombatDefinitions& definitions, int dealt_damage);

} // namespace ew4::rules
