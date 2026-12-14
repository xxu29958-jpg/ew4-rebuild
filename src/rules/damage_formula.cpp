#include "rules/damage_formula.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace ew4::rules {

std::int32_t checked_integer(std::int64_t value) {
    if (value < std::numeric_limits<std::int32_t>::min()
        || value > std::numeric_limits<std::int32_t>::max()) {
        throw std::overflow_error("Damage integer exceeds the reference's 32-bit range");
    }
    return static_cast<std::int32_t>(value);
}

FlatModifiers flat_modifiers(const DamageUnitInput& unit, std::int32_t roll_count) {
    const damage_detail::Modifiers terms{unit.morale, unit.commander_category_ability, unit.veteran_level,
        unit.equipment_attack, unit.equipment_defense, unit.adjacent_attack, unit.adjacent_defense};
    return {checked_integer(terms.attack(roll_count)), checked_integer(terms.defense(roll_count))};
}

std::int32_t scale_damage(std::int32_t raw, const DamageDirectionInput& direction) {
    const float scaled = damage_detail::scale(static_cast<float>(raw), direction.multiplier,
                                               direction.target_defense_reduction);
    if (!std::isfinite(scaled) || static_cast<double>(scaled) < -2147483648.0
        || static_cast<double>(scaled) >= 2147483648.0) {
        throw std::overflow_error("Scaled damage is not a finite 32-bit integer");
    }
    return std::max(1, static_cast<std::int32_t>(scaled));
}

} // namespace ew4::rules
