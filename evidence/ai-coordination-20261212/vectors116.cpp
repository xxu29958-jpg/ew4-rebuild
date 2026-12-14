// Boundaries of the live feature adapter and deployed model. No state or assets.
#include "rules/theater_scsa.hpp"
#include "rules/calibrated_combat_model.hpp"
#include <array>
#include <bit>
#include <cstdint>
#include <iostream>
#include <limits>

using namespace ew4::rules;
int main() {
    std::ios::sync_with_stdio(false);
    std::uint32_t state = 0x1c67781d;
    auto next = [&] {
        state = state * 1664525u + 1013904223u;
        return state >> 9;
    };
    constexpr int high = std::numeric_limits<int>::max();
    constexpr std::array samples{-high - 1, -2, -1, 0, 1, 2, 3, 5, 6, 7, 8, 9, 12, 24, 29, 30,
                                 31, 50, 51, 69, 70, 71, 99, 100, 101, 250, 999, 1000, 1001, 4400, high-1, high};
    auto pick = [&] { return samples[next() % samples.size()]; };
    auto profile = [&] {
        return CombinedArmsProfile{pick(), pick(), pick(), pick(), pick(), pick(), pick(), pick()};
    };
    auto emit = [](float f) { std::cout << std::bit_cast<std::uint32_t>(f) << '\t'; };
    for (int i = 0; i < 65536; ++i) {
        AbstractSubFront s{};
        s.own_strength = pick();
        s.own_units = pick();
        s.enemy_strength = pick();
        s.allied_strength = pick();
        s.supply_health = pick();
        s.intel_confidence = pick();
        s.own_arms = profile();
        s.enemy_arms = profile();
        if (i % 8 == 0) {
            s.own_arms.inf_strength = s.own_arms.cav_strength = s.own_arms.art_strength = 0;
        } else if (i % 8 == 1) {
            s.own_arms.inf_strength = high;
            s.own_arms.cav_strength = (i >> 3) % 5;
            s.own_arms.art_strength = 0;
        }
        s.geometry = {pick(), pick(), pick(), pick(), pick(), pick(), pick(), pick(), pick(), -1};
        constexpr std::array tiers{0, 29, 30, 31, 69, 70, 71, 100};
        s.geometry.target_fort_durability_pct = tiers[(i >> 5) % tiers.size()];
        const int atk = pick(), def = pick(), eta = pick(), isolated = pick(), other = pick(), prior = pick();
        const auto fv = build_subfront_combat_features(s, static_cast<FrontMission>(i & 3),
            atk, def, eta, (i & 4) != 0, isolated, 1 + ((i >> 4) & 1), other, prior);
        for (float value : fv.x) emit(value);
        emit(s.enemy_arms.combined_arms_balance());
        const auto p = default_calibrated_combat_model().predict_all(fv);
        for (float f : {p.p_siege_capture, p.siege_logit_std, p.siege_epistemic_prob_std, p.p_front_hold,
            p.hold_logit_std, p.hold_epistemic_prob_std, p.friendly_attrition_mean, p.friendly_attrition_epistemic_std,
            p.friendly_attrition_total_std, p.enemy_attrition_mean, p.enemy_attrition_epistemic_std, p.enemy_attrition_total_std,
            p.withdrawal_survival_mean, p.withdrawal_survival_epistemic_std, p.withdrawal_survival_total_std,
            p.combined_epistemic_sigma()}) emit(f);
        std::cout << '\n';
    }
    return std::cout ? 0 : 1;
}
