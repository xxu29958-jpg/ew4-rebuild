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
    std::int64_t morale_attack = 0;
    std::int64_t morale_defense = 0;
    if (unit.morale == 1) {
        morale_attack = roll_count;
    } else if (unit.morale == -1) {
        morale_attack = -roll_count;
        morale_defense = -roll_count;
    } else if (unit.morale < -1) {
        morale_attack = -2 * roll_count;
        morale_defense = -2 * roll_count;
    }
    const auto ability = static_cast<std::int64_t>(unit.commander_category_ability)
                       * std::min(roll_count, 5);
    return {
        checked_integer(morale_attack + ability + unit.equipment_attack + unit.adjacent_attack),
        checked_integer(morale_defense + unit.equipment_defense + unit.adjacent_defense
                        + 2 * std::min(unit.veteran_level, 5))
    };
}

std::int32_t scale_damage(std::int32_t raw, const DamageDirectionInput& direction) {
    // Keep single-precision operation order: subtract, multiply modifiers,
    // multiply integer damage, truncate toward zero, then clamp to at least 1.
    const float retained = 1.0f - direction.target_defense_reduction;
    const float factor = retained * direction.multiplier;
    const float scaled = factor * static_cast<float>(raw);
    if (!std::isfinite(scaled) || static_cast<double>(scaled) < -2147483648.0
        || static_cast<double>(scaled) >= 2147483648.0) {
        throw std::overflow_error("Scaled damage is not a finite 32-bit integer");
    }
    return std::max(1, static_cast<std::int32_t>(scaled));
}

} // namespace ew4::rules
