#pragma once
#include <optional>

namespace ew4::rules {

struct DamageExchangeInput;
struct DamageResult;
class BattleRandom;

// With a steady attack, contract ordinary outgoing damage toward its mean.
struct SteadyAttack {
    double average;
    double retained_spread;
    int minimum;
    int maximum;
    double ordinary_kill_chance;
    double steady_kill_chance;
};
std::optional<SteadyAttack> steady_attack_profile(const DamageExchangeInput& exchange);
DamageResult calculate_damage(const DamageExchangeInput& input, BattleRandom& random, const SteadyAttack* steady);

} // namespace ew4::rules
