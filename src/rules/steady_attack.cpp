#include "rules/damage_formula.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

namespace ew4::rules {

namespace {
// BattleRandom exposes 32768 possible values before the original remainder operation.
const std::vector<double>& ordinary_sums(int count, int maximum) {
    thread_local std::map<std::pair<int, int>, std::vector<double>> cache;
    const auto key = std::pair{count, maximum};
    if (auto found = cache.find(key); found != cache.end()) return found->second;
    const int last_face = std::min(maximum, 32767);
    const auto faces = static_cast<std::int64_t>(maximum) + 1;
    std::vector<double> weights{1.0};
    for (int i = 0; i < count; ++i) {
        // Convolution with two constant-height rectangles, using a sliding sum.
        std::vector<double> next(weights.size() + last_face);
        const int extra = static_cast<int>(32768 % faces);
        const double quotient = static_cast<double>(32768 / faces);
        double window = 0, extra_window = 0;
        for (int n = 0; n < static_cast<int>(next.size()); ++n) {
            const double incoming = n < static_cast<int>(weights.size()) ? weights[n] : 0;
            window += incoming;
            extra_window += incoming;
            if (n > last_face) window -= weights[n - last_face - 1];
            if (n >= extra && n - extra < static_cast<int>(weights.size())) extra_window -= weights[n - extra];
            next[n] = std::max(0.0, (window * quotient + extra_window) / 32768);
        }
        weights = std::move(next);
    }
    return cache.emplace(key, std::move(weights)).first->second;
}

double steady_value(const SteadyAttack& profile, int normal) {
    return profile.average + profile.retained_spread * (normal - profile.average);
}
} // namespace

std::optional<SteadyAttack> steady_attack_profile(const DamageExchangeInput& exchange) {
    const auto& unit = exchange.attacker;
    if (exchange.ruleset != BattleRuleset::steady || !unit.has_steady_skill ||
        unit.maximum_attack <= unit.minimum_attack) return {};
    const int count = damage_roll_count(unit);
    const int defending = damage_roll_count(exchange.defender);
    const auto offset = std::int64_t{flat_modifiers(unit, count).attack} -
                        flat_modifiers(exchange.defender, defending).defense;
    const auto damage = [&](int sum) { return scale_damage(checked_integer(sum + offset), exchange.attack); };
    const auto& sums = ordinary_sums(count, unit.maximum_attack);
    const int peak = damage(checked_integer(std::int64_t{count} * unit.maximum_attack));
    const int low = damage(0);
    if (peak - low < 2) return {};
    const double critical = unit.has_skill_31 ? 3280.0 / 32768 : 0.0;
    double average = critical * peak;
    for (int i = 0; i < static_cast<int>(sums.size()); ++i)
        average += (1 - critical) * sums[i] * damage(i);
    // An integer band strictly between both endpoints must contain the original mean.
    if (average < low + 1 || average > peak - 1) return {};
    SteadyAttack result{};
    result.average = average;
    result.retained_spread = std::min({0.5, 1 - 1 / (average - low), 1 - 1 / (peak - average)});
    result.minimum = std::max(low + 1, static_cast<int>(std::floor(steady_value(result, low))));
    result.maximum = std::min(peak - 1, static_cast<int>(std::ceil(steady_value(result, peak))));
    const int hp = exchange.defender.strength;
    const double defense_proc = exchange.defender.has_skill_32 ? 3280.0 / 32768 : 0;
    const auto add = [&](int value, double probability) {
        if (value >= hp) result.ordinary_kill_chance += probability;
        result.steady_kill_chance += probability * std::clamp(steady_value(result, value) - (hp - 1), 0.0, 1.0);
    };
    for (int i = 0; i < static_cast<int>(sums.size()); ++i)
        add(damage(i), sums[i] * (1 - critical) * (1 - defense_proc));
    add(peak, critical * (1 - defense_proc));
    if (hp <= 1) result.ordinary_kill_chance = result.steady_kill_chance = 1;
    return result;
}

DamageResult calculate_damage(const DamageExchangeInput& input, BattleRandom& random, const SteadyAttack* steady) {
    if (!steady) return calculate_damage(input, random);
    auto next_random = random;
    auto result = calculate_damage(input, next_random);
    result.steady = true;
    result.attacker_maximum_rolls = false;
    if (!result.defender_reduces_damage_to_one) {
        const double value = steady_value(*steady, result.damage_to_defender);
        const int whole = static_cast<int>(std::floor(value));
        const int threshold = static_cast<int>(std::round((value - whole) * 32768));
        const bool round_up = threshold > 0 && next_random.draw(32768) < threshold;
        result.damage_to_defender = std::clamp(whole + static_cast<int>(round_up), steady->minimum, steady->maximum);
    }
    random = next_random;
    return result;
}

} // namespace ew4::rules
