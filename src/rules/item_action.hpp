#pragma once
#include "rules/combat_inputs.hpp"

namespace ew4::rules {
// Unit eligibility/effect from the frozen original. Inventory ownership and
// current-player authority belong to the career command, not this unit helper.
bool can_use_item(const CombatUnitSnapshot &, const CombatDefinitions &, int item);
bool use_item(CombatUnitSnapshot &, const CombatDefinitions &, int item);
} // namespace ew4::rules
