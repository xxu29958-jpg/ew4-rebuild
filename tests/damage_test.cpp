#include "rules/damage.hpp"

#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace ew4::rules;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

DamageUnitInput unit(int strength, int maximum, int grade, int minimum_attack,
                     int maximum_attack, int ability = 0, int veteran = 0) {
    DamageUnitInput value;
    value.strength = strength;
    value.maximum_strength = maximum;
    value.grade = grade;
    value.minimum_attack = minimum_attack;
    value.maximum_attack = maximum_attack;
    value.commander_category_ability = ability;
    value.veteran_level = veteran;
    return value;
}

void observed_exchange(const DamageExchangeInput& input, std::uint64_t initial_state,
                       std::uint64_t final_state, int attack, int counter,
                       int attack_sum, int counter_sum) {
    BattleRandom random;
    random.restore_state(initial_state);
    const auto result = calculate_damage(input, random);
    require(result.damage_to_defender == attack, "Original outgoing damage diverged");
    require(result.damage_to_attacker == counter, "Original counter damage diverged");
    require(result.attack_rolls.sum == attack_sum, "Original attacker roll sum diverged");
    require(result.counterattack_rolls.sum == counter_sum, "Original defender roll sum diverged");
    require(random.state() == final_state, "Damage calculation consumed the wrong random draws");
}

void observed_cases() {
    // Outputs, roll sums and final RNG states are observations, not calculated
    // by this implementation. Sources: evidence/baseline/damage-formula.json.
    DamageExchangeInput naval;
    naval.attacker = unit(181, 216, 0, 1, 11, 5, 1);
    naval.defender = unit(47, 125, 0, 2, 10);
    naval.counterattack_eligible = true;
    naval.attack.multiplier = 1.25f;
    naval.counterattack.multiplier = 1.25f * 0.9f;
    observed_exchange(naval, 0x92a1a29cc1bbb05fULL, 0xe4e9d4970f3e862eULL,
                      61, 24, 24, 24);
    observed_exchange(naval, 0xcea4cf9f2d128b23ULL, 0xdd7266fafa5aea62ULL,
                      78, 21, 38, 21);

    DamageExchangeInput coastal;
    coastal.attacker = unit(222, 244, 0, 1, 11, 4, 1);
    coastal.attacker.equipment_attack = 2;
    coastal.defender = unit(41, 90, 0, 1, 11, 0, 1);
    coastal.counterattack_eligible = true;
    coastal.attack.multiplier = 1.2f;
    coastal.counterattack.multiplier = (1.25f * 0.9f) * 2.0f;
    observed_exchange(coastal, 0x8fcd60ac9e1f7971ULL, 0x0267b9b22213eb38ULL,
                      69, 76, 38, 36);

    DamageExchangeInput city;
    city.attacker = unit(216, 216, 0, 2, 11, 3, 1);
    city.attacker.equipment_attack = 2;
    city.defender = unit(151, 179, 1, 3, 8, 2, 2);
    city.counterattack_eligible = false;
    city.attack.multiplier = 0.95f;
    // Source building level 6 selects XML index 5, avoid=18 (0x69290).
    // This input resolver is investigated separately from numeric calculation.
    city.attack.target_defense_reduction = 18.0f / 100.0f;
    observed_exchange(city, 0xa7da42ae8bdb664fULL, 0xd9b8ec5ba350db7aULL,
                      27, 0, 22, 0);

    DamageExchangeInput infantry;
    infantry.attacker = unit(30, 60, 0, 3, 6);
    infantry.defender = unit(70, 70, 0, 4, 6);
    infantry.counterattack_eligible = true;
    observed_exchange(infantry, 0x56b07c4122ee7455ULL, 0xdb0ef178ba9ed30cULL,
                      14, 16, 14, 16);
    BattleRandom random;
    random.restore_state(0x56b07c4122ee7455ULL);
    const auto result = calculate_damage(infantry, random);
    require(result.attack_rolls.values[0] == 0 && result.counterattack_rolls.values[0] == 0,
            "The displayed minimum was incorrectly used as a random lower bound");
}

void static_boundaries() {
    constexpr std::array<int, 12> strengths{5, 6, 15, 16, 30, 31, 50, 51, 65, 66, 80, 81};
    constexpr std::array<int, 12> counts{1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7};
    auto probe = unit(1, 100, 2, 1, 1);
    for (std::size_t index = 0; index < strengths.size(); ++index) {
        probe.strength = strengths[index];
        require(damage_roll_count(probe) == counts[index], "Strict health threshold changed");
    }
    probe = unit(509, 1000, 0, 1, 1);
    require(damage_roll_count(probe) == 4, "Health percentage did not truncate first");
    probe.strength = 1;
    probe.use_full_strength_rolls = true;
    require(damage_roll_count(probe) == 5, "Full-strength effect did not bypass health");

    DamageExchangeInput fixed;
    fixed.attacker = unit(100, 100, 2, 1, 1, 4);
    fixed.defender = unit(100, 100, 0, 1, 1);
    BattleRandom random(1);
    const auto unchanged_state = random.state();
    auto result = calculate_damage(fixed, random);
    require(result.damage_to_defender == 27 && random.state() == unchanged_state,
            "Commander bonus cap or fixed-attack RNG behavior changed");
    fixed.attacker.minimum_attack = 2;
    result = calculate_damage(fixed, random);
    require(result.attack_rolls.sum == 14 && random.state() == unchanged_state,
            "Maximum below minimum must use minimum without random draws");

    fixed.attacker = unit(100, 100, 0, 5, 5);
    fixed.defender = unit(100, 100, 0, 5, 5);
    fixed.counterattack_eligible = true;
    fixed.attacker.morale = 1;
    result = calculate_damage(fixed, random);
    require(result.damage_to_defender == 30 && result.damage_to_attacker == 25,
            "High morale incorrectly changed defense");
    fixed.attacker.morale = -1;
    result = calculate_damage(fixed, random);
    require(result.damage_to_defender == 20 && result.damage_to_attacker == 30,
            "Low morale attack/defense changed");
    fixed.attacker.morale = -3;
    result = calculate_damage(fixed, random);
    require(result.damage_to_defender == 15 && result.damage_to_attacker == 35,
            "Very low morale attack/defense changed");
    fixed.attacker.morale = 0;
    fixed.defender.veteran_level = 99;
    fixed.defender.equipment_defense = 3;
    fixed.defender.adjacent_defense = 2;
    fixed.attacker.equipment_attack = 4;
    fixed.attacker.adjacent_attack = 1;
    result = calculate_damage(fixed, random);
    require(result.damage_to_defender == 15, "Flat bonuses or veteran cap changed");
    fixed.defender.equipment_defense = 100;
    require(calculate_damage(fixed, random).damage_to_defender == 1,
            "Nonpositive damage was not clamped after scaling");
}

void proc_order_and_failure() {
    DamageExchangeInput input;
    input.attacker = unit(100, 100, 0, 1, 11);
    input.defender = unit(100, 100, 0, 1, 11);
    input.attacker.has_skill_31 = true;
    input.defender.has_skill_32 = true;
    BattleRandom random(51); // Independent arithmetic: proc draws 5, 0.
    auto result = calculate_damage(input, random);
    require(result.attacker_maximum_rolls && result.defender_reduces_damage_to_one
            && result.attack_rolls.sum == 55 && result.damage_to_defender == 1
            && result.counterattack_rolls.count == 0 && random.state() == 0x29dfb704845ULL,
            "Proc order, forced maximum or no-counter draw consumption changed");
    input.defender.has_skill_32 = false;
    random.seed(83); // First draw 9: proc succeeds and skips all attack draws.
    result = calculate_damage(input, random);
    require(result.attacker_maximum_rolls && random.state() == 0x135a9caULL,
            "Proc failed at inclusive boundary 9");
    random.seed(22); // First draw 10: proc fails.
    require(!calculate_damage(input, random).attacker_maximum_rolls,
            "Proc incorrectly succeeded at 10");

    const auto before_failure = random.state();
    input.attack.multiplier = std::numeric_limits<float>::max();
    bool rejected = false;
    try { (void)calculate_damage(input, random); }
    catch (const std::overflow_error&) { rejected = true; }
    require(rejected && random.state() == before_failure, "Failed calculation advanced RNG");
    input.attack.multiplier = 1.0f;
    input.defender.maximum_strength = 0;
    rejected = false;
    try { (void)calculate_damage(input, random); }
    catch (const std::invalid_argument&) { rejected = true; }
    require(rejected && random.state() == before_failure, "Invalid input was accepted");
}
} // namespace

int main() {
    try {
        observed_cases();
        static_boundaries();
        proc_order_and_failure();
        std::cout << "PASS: five original exchanges, thresholds, modifiers, proc order and failure state\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
