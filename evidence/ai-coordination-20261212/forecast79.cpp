// Domain adapter parity and interval-bound probe, no live simulation.
#include "rules/theater_forward_internal.hpp"
#include <array>
#include <bit>
#include <cstdint>
#include <iostream>
using namespace ew4::rules;
using namespace ew4::rules::theater_search;

int main() {
    std::ios::sync_with_stdio(false);
    std::cout << "mission\town\tother\tflags\teta\tinverted\traw\thold\tdigest_input\n";
    for (int mission = 0; mission < 4; ++mission)
    for (int own : {0, 1, 14, 26, 29, 30, 39, 40, 50, 75, 100, 200, 400, 1000})
    for (int other : {0, 1, 5, 40, 50, 100, 200, 333, 1200, 3345, 6200, 20000})
    for (int flags = 0; flags < 64; ++flags)
    for (int eta : {1, 3, 7}) {
        SimSubFront s{};
        auto& v = s.state;
        s.mission = static_cast<FrontMission>(mission);
        v.own_strength = own;
        v.enemy_strength = other;
        v.own_units = (own + 99) / 100;
        v.enemy_units = (other + 99) / 100;
        v.own_arms.inf_strength = own;
        v.enemy_arms.inf_strength = other;
        v.own_arms.avg_health_permille = flags & 32 ? 120 : 1000;
        v.key_city_tile = flags & 1 ? 3 : -1;
        v.target_tile = flags & 4 ? -1 : 4;
        v.key_city_value = 190;
        v.attack_target_value = 140;
        v.city_threatened = (flags & 2) != 0;
        v.allied_strength = flags & 8 ? 71 : 0;
        const int prior = s.target_unobserved_prior = (flags & 16 ? 40 : 0);
        const bool remote = (flags & 16) != 0, stalled = (flags & 32) != 0;
        const auto fv = build_subfront_combat_features(v, s.mission, 0, 0, eta, false, 0, 1, 0, prior);
        const auto pred = default_calibrated_combat_model().predict_all(fv);
        const auto legacy = compute_legacy_lanchester_pred(v, s.mission, prior, eta, remote);
        bool inverted = v.key_city_tile >= 0 && v.city_threatened && (own > 0 || v.allied_strength > 0) &&
                        !mission && other > own + v.allied_strength / 2 && pred.p_front_hold < .04f;
        update_subfront_bayesian(s, 1, 0, eta, remote, stalled, true);
        std::cout << mission << '\t' << own << '\t' << other << '\t' << flags << '\t' << eta << '\t'
                  << inverted << '\t' << pred.p_front_hold << '\t' << s.p_front_hold << '\t';
        for (float x : fv.x) std::cout << std::bit_cast<std::uint32_t>(x) << ',';
        for (float x : {pred.p_front_hold, s.p_front_hold, s.p_siege_capture, s.advance_momentum_f,
                         s.predictive_sigma, legacy.p_cap, legacy.p_hold, legacy.own_loss, legacy.foe_loss})
            std::cout << std::bit_cast<std::uint32_t>(x) << ',';
        std::cout << v.own_strength << ',' << v.enemy_strength << ',' << s.target_captured << ',' << s.key_city_held << '\n';
    }
    return std::cout ? 0 : 1;
}
