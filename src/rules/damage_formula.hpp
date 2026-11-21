#pragma once
#include "rules/damage.hpp"

namespace ew4::rules {

struct FlatModifiers {
    std::int32_t attack;
    std::int32_t defense;
};

std::int32_t checked_integer(std::int64_t value);
FlatModifiers flat_modifiers(const DamageUnitInput& unit, std::int32_t roll_count);
std::int32_t scale_damage(std::int32_t raw, const DamageDirectionInput& direction);

} // namespace ew4::rules
