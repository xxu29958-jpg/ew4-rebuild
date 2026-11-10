#pragma once

#include "rules/combat_inputs.hpp"

namespace ew4::rules {

// Direct training promotion (original 522a0). Keeps damage experience intact.
// Returns restored strength; at level five it changes nothing.
std::int32_t promote_veteran(CombatUnitSnapshot& unit);

// Unit-state operations, not a complete attack executor. A death result still
// needs the tile/country/event consumers; this function does not remove a unit.
bool apply_strength_damage(CombatUnitSnapshot& unit, std::int32_t damage);

struct VeteranUpgrade {
    std::int32_t previous_level;
    std::int32_t new_level;
    std::int32_t experience_spent;
    std::int32_t strength_restored;
};

// Call only for a surviving unit, after its incoming damage is applied. The
// original awards outgoing calculated damage and upgrades at most once per
// call. Commander rank/nobility progression is a separate, unimplemented rule.
std::optional<VeteranUpgrade> award_damage_experience(CombatUnitSnapshot& unit,
                                                     const CombatDefinitions& definitions,
                                                     std::int32_t calculated_damage);

} // namespace ew4::rules
