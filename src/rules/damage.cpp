#include "rules/damage.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace ew4::rules {
namespace {

std::int32_t checked_integer(std::int64_t value) {
    if (value < std::numeric_limits<std::int32_t>::min()
        || value > std::numeric_limits<std::int32_t>::max()) {
        throw std::overflow_error("Damage integer exceeds the reference's 32-bit range");
    }
    return static_cast<std::int32_t>(value);
}

void validate_unit(const DamageUnitInput& unit) {
    if (unit.strength <= 0 || unit.maximum_strength <= 0
        || unit.grade < 0 || unit.grade > 2 || unit.veteran_level < 0
        || unit.minimum_attack < 0 || unit.maximum_attack < 0
        || unit.maximum_attack == std::numeric_limits<std::int32_t>::max()) {
        throw std::invalid_argument("Invalid live-unit damage input");
    }
}

void validate_direction(const DamageDirectionInput& direction) {
    if (!std::isfinite(direction.multiplier)
        || !std::isfinite(direction.target_defense_reduction)) {
        throw std::invalid_argument("Damage modifiers must be finite");
    }
}

struct FlatModifiers {
    std::int32_t attack;
    std::int32_t defense;
};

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

DamageRolls roll_damage(const DamageUnitInput& unit, std::int32_t count,
                       bool force_maximum, BattleRandom& random) {
    DamageRolls result;
    result.count = count;
    std::int64_t sum = 0;
    for (std::int32_t index = 0; index < count; ++index) {
        std::int32_t value;
        if (unit.maximum_attack <= unit.minimum_attack) {
            value = unit.minimum_attack;
        } else if (force_maximum) {
            value = unit.maximum_attack;
        } else {
            // The minimum is NOT the lower bound of this random draw.
            value = random.draw(unit.maximum_attack + 1);
        }
        result.values[static_cast<std::size_t>(index)] = value;
        sum += value;
    }
    result.sum = checked_integer(sum);
    return result;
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

} // namespace

std::int32_t damage_roll_count(const DamageUnitInput& unit) {
    validate_unit(unit);
    constexpr std::array<std::int32_t, 6> thresholds{5, 15, 30, 50, 65, 80};
    const auto percent = unit.use_full_strength_rolls ? std::int64_t{100}
        : static_cast<std::int64_t>(unit.strength) * 100 / unit.maximum_strength;
    for (std::int32_t index = unit.grade + 3; index >= 0; --index) {
        if (percent > thresholds[static_cast<std::size_t>(index)]) return index + 2;
    }
    return 1;
}

DamageResult calculate_damage(const DamageExchangeInput& input, BattleRandom& random) {
    const auto attacker_count = damage_roll_count(input.attacker);
    const auto defender_count = damage_roll_count(input.defender);
    validate_direction(input.attack);
    validate_direction(input.counterattack);
    const auto attacker_flat = flat_modifiers(input.attacker, attacker_count);
    const auto defender_flat = flat_modifiers(input.defender, defender_count);
    auto next_random = random;
    DamageResult result;

    // Proc order precedes both roll loops. Defense proc still consumes its draw
    // when the defender cannot counterattack.
    if (input.attacker.has_skill_31) {
        result.attacker_maximum_rolls = next_random.draw(100) <= 9;
    }
    if (input.defender.has_skill_32) {
        result.defender_reduces_damage_to_one = next_random.draw(100) <= 9;
    }
    result.attack_rolls = roll_damage(input.attacker, attacker_count,
                                      result.attacker_maximum_rolls, next_random);
    if (input.counterattack_eligible) {
        result.counterattack_rolls = roll_damage(input.defender, defender_count, false, next_random);
        result.counterattack_rolls.before_multipliers = checked_integer(
            static_cast<std::int64_t>(result.counterattack_rolls.sum)
            + defender_flat.attack - attacker_flat.defense);
        result.damage_to_attacker = scale_damage(result.counterattack_rolls.before_multipliers,
                                                  input.counterattack);
    }
    result.attack_rolls.before_multipliers = checked_integer(
        static_cast<std::int64_t>(result.attack_rolls.sum)
        + attacker_flat.attack - defender_flat.defense);
    result.damage_to_defender = scale_damage(result.attack_rolls.before_multipliers, input.attack);
    if (result.defender_reduces_damage_to_one) result.damage_to_defender = 1;
    random = next_random;
    return result;
}

} // namespace ew4::rules
