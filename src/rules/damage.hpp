#pragma once

#include "rules/battle_random.hpp"

#include <array>
#include <cstdint>
#include "rules/steady_attack.hpp"

namespace ew4::rules {

enum class BattleRuleset { classic, steady };

constexpr BattleRuleset offline_battle_rules(int mode, BattleRuleset preferred = BattleRuleset::steady) {
    return (mode == 1 || mode == 2) ? preferred : BattleRuleset::classic;
}

// Immutable calculation inputs, NOT a second owner of unit state. Definition,
// active-skill, equipment, adjacency and terrain consumers must resolve these
// from the authoritative position. See DAMAGE-FORMULA.md for evidence/gaps.
struct DamageUnitInput {
    std::int32_t strength = 1;
    std::int32_t maximum_strength = 1;
    std::int32_t grade = 0;
    std::int32_t minimum_attack = 0; // After active skill increments.
    std::int32_t maximum_attack = 0;
    std::int32_t morale = 0;
    std::int32_t veteran_level = 0;
    std::int32_t commander_category_ability = 0;
    std::int32_t equipment_attack = 0;
    std::int32_t equipment_defense = 0;
    std::int32_t adjacent_attack = 0;
    std::int32_t adjacent_defense = 0;
    bool use_full_strength_rolls = false; // Infantry skill 15 or item function 4.
    bool has_steady_skill = false;
    bool has_skill_31 = false;
    bool has_skill_32 = false;
};

struct DamageDirectionInput {
    // Already resolved, in the original multiplication order. This API does not
    // infer weapon, terrain, building, AI-country or active-skill effects.
    float multiplier = 1.0f;
    float target_defense_reduction = 0.0f;
};

struct DamageExchangeInput {
    DamageUnitInput attacker;
    DamageUnitInput defender;
    bool counterattack_eligible = false;
    DamageDirectionInput attack;
    DamageDirectionInput counterattack;
    BattleRuleset ruleset = BattleRuleset::classic;
};

struct DamageRolls {
    std::int32_t count = 0;
    std::array<std::int32_t, 7> values{};
    std::int32_t sum = 0;
    std::int32_t before_multipliers = 0;
};

struct DamageResult {
    std::int32_t damage_to_defender = 0;
    std::int32_t damage_to_attacker = 0;
    bool attacker_maximum_rolls = false;
    bool defender_reduces_damage_to_one = false;
    DamageRolls attack_rolls;
    DamageRolls counterattack_rolls;
    bool steady = false;
};

std::int32_t damage_roll_count(const DamageUnitInput& unit);
DamageResult calculate_damage(const DamageExchangeInput& input, BattleRandom& random);

} // namespace ew4::rules
