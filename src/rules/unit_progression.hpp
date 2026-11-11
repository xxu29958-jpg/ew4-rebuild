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

// Attack settlement calls this only while the unit still exists after damage.
// A retained zero-strength unit can be upgraded by the original scalar call;
// removing casualties before awarding experience remains the caller's duty.
// Awards calculated damage and upgrades at most once per call.
std::optional<VeteranUpgrade> award_damage_experience(CombatUnitSnapshot& unit,
                                                     const CombatDefinitions& definitions,
                                                     std::int32_t calculated_damage);

} // namespace ew4::rules
