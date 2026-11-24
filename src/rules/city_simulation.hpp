#pragma once

#include "rules/combat_inputs.hpp"

namespace ew4::rules {

// Locked 3-tier visual/simulation bands for city prosperity & structural durability.
int prosperity_tier(int prosperity);
int durability_tier(int durability);

// Combined economic output multiplier in permille (1000 = neutral 1.0x).
// Standard/intact (prosperity=50, durability=100) yields 1000 permille.
int city_income_permille(const ConstructionSnapshot& building);
int durability_supply_permille(const ConstructionSnapshot& building);

// Initializes dynamic city and fortification state for theater campaigns.
void initialize_dynamic_battlefield(CombatSnapshot& board, const CombatDefinitions& definitions);

// Population cost and ruin gating for recruitment / city construction.
int recruit_manpower_cost(ArmyCategory category);
bool can_city_recruit_dynamic(const ConstructionSnapshot& building, ArmyCategory category);
void consume_recruit_manpower(ConstructionSnapshot& building, ArmyCategory category);

// Turn-based peacetime recovery and siege/blockade attrition.
void advance_city_turn(CombatSnapshot& board, const CombatDefinitions& definitions, int country_id, int round);

// Structural bombardment damage and decoupled capture shock (A09 invariants).
void apply_city_bombardment(CombatTileSnapshot& target_tile, const ArmyDefinition& attacker_army, int dealt_damage);
void apply_city_capture_effects(CombatTileSnapshot& captured_tile);

// Explicit repair action: restores durability ONLY, keeping population & prosperity decoupled (A09).
ResourceAmounts repair_construction_cost(const ConstructionSnapshot& building);
bool can_repair_construction(const CombatSnapshot& board, int country_id, int tile_id);
bool execute_repair_construction(CombatSnapshot& board, int country_id, int tile_id);

} // namespace ew4::rules
