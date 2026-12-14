#pragma once
#include "rules/damage.hpp"

#include <algorithm>

namespace ew4::rules {

// Shared by the checked calculation and the bounded local forecast. Callers
// validate or project their own inputs before entering these arithmetic steps.
namespace damage_detail {
inline int roll_count(int strength, int maximum, int grade, bool full) noexcept {
    constexpr std::array<int, 6> thresholds{5, 15, 30, 50, 65, 80};
    const auto percent = full ? std::int64_t{100} : std::int64_t{strength} * 100 / maximum;
    for (int i = grade + 3; i >= 0; --i) {
        if (percent > thresholds[static_cast<std::size_t>(i)]) return i + 2;
    }
    return 1;
}

struct Modifiers {
    int morale, ability, veteran;
    int equipment_attack, equipment_defense;
    int adjacent_attack, adjacent_defense;

    std::int64_t attack(int rolls) const noexcept {
        const int factor = morale == 1 ? 1 : morale == -1 ? -1 : morale < -1 ? -2 : 0;
        return std::int64_t{factor} * rolls + std::int64_t{ability} * std::min(rolls, 5)
             + equipment_attack + adjacent_attack;
    }
    std::int64_t defense(int rolls) const noexcept {
        const int factor = morale == -1 ? -1 : morale < -1 ? -2 : 0;
        return std::int64_t{factor} * rolls + equipment_defense + adjacent_defense
             + std::int64_t{2} * std::min(veteran, 5);
    }
};

inline float scale(float raw, float multiplier, float reduction) noexcept {
    // Order and precision matter before the final truncation.
    const float retained = 1.0f - reduction;
    const float factor = retained * multiplier;
    return factor * raw;
}
} // namespace damage_detail

struct FlatModifiers {
    std::int32_t attack;
    std::int32_t defense;
};

std::int32_t checked_integer(std::int64_t value);
FlatModifiers flat_modifiers(const DamageUnitInput& unit, std::int32_t roll_count);
std::int32_t scale_damage(std::int32_t raw, const DamageDirectionInput& direction);

} // namespace ew4::rules
