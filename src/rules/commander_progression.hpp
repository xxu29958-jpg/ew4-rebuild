#pragma once
#include "rules/combat_inputs.hpp"

namespace ew4::rules {
bool award_commander_rank(CommanderSnapshot &commander, const CombatDefinitions &definitions, int amount);
bool award_commander_nobility(CommanderSnapshot &commander, const CombatDefinitions &definitions, int amount);
// Active attacker only, after ordinary veteran experience. Returns whether the
// rank changed; the original immediately rescales current/max strength here.
bool credit_commander_attack(CombatUnitSnapshot &unit, const CombatDefinitions &definitions, int damage, int mode);
void credit_commander_kill(CombatUnitSnapshot *unit, const CombatDefinitions &definitions, int value, int mode);
void credit_commander_capture(CombatUnitSnapshot &unit, const CombatDefinitions &definitions,
                              const ConstructionSnapshot &building, int mode);
} // namespace ew4::rules
