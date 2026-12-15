// Windows x64. Compare the requested values to a full evaluation on the same input.
// Compile the probe and production library separately, without link-time optimization.
#define NOMINMAX
#include <windows.h>
#include "rules/calibrated_combat_model.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

using namespace ew4::rules;
using Inputs = std::vector<CombatFeatureVector>;

static void compare(const CalibratedCombatModel& m, const CombatFeatureVector& x) {
    const auto full = m.predict_all(x);
    const auto u = m.predict_urgency(x);
    const auto s = m.predict_subfront(x);
    const auto w = m.predict_withdrawal_survival(x);
    auto same = [](float a, float b) {
        if (std::bit_cast<std::uint32_t>(a) != std::bit_cast<std::uint32_t>(b))
            throw std::logic_error("prediction mismatch");
    };
    same(u.p_siege_capture, full.p_siege_capture);
    same(u.friendly_attrition_mean, full.friendly_attrition_mean);
    same(s.p_siege_capture, full.p_siege_capture);
    same(s.p_front_hold, full.p_front_hold);
    same(s.friendly_attrition_mean, full.friendly_attrition_mean);
    same(s.enemy_attrition_mean, full.enemy_attrition_mean);
    same(s.predictive_sigma, full.combined_epistemic_sigma());
    same(w.mean, full.withdrawal_survival_mean);
    same(w.epistemic_std, full.withdrawal_survival_epistemic_std);
    same(w.total_std, full.withdrawal_survival_total_std);
}

template<int Path, bool Subset>
double run(const CalibratedCombatModel& m, const Inputs& rows) {
    double sum = 0;
    for (const auto& x : rows) {
        if constexpr (Subset && Path == 0) {
            const auto p = m.predict_urgency(x);
            sum += p.p_siege_capture + p.friendly_attrition_mean;
        } else if constexpr (Subset && Path == 1) {
            const auto p = m.predict_subfront(x);
            sum += p.p_siege_capture + p.p_front_hold + p.friendly_attrition_mean + p.enemy_attrition_mean +
                   p.predictive_sigma;
        } else if constexpr (Subset && Path == 2) {
            const auto p = m.predict_withdrawal_survival(x);
            sum += p.mean + p.epistemic_std;
        } else {
            const auto p = m.predict_all(x);
            if constexpr (Path == 0)
                sum += p.p_siege_capture + p.friendly_attrition_mean;
            if constexpr (Path == 1)
                sum += p.p_siege_capture + p.p_front_hold + p.friendly_attrition_mean + p.enemy_attrition_mean +
                       p.combined_epistemic_sigma();
            if constexpr (Path == 2)
                sum += p.withdrawal_survival_mean + p.withdrawal_survival_epistemic_std;
        }
    }
    return sum;
}

template<int Path>
void measure(const CalibratedCombatModel& m, const Inputs& rows, int trial) {
    using Clock = std::chrono::steady_clock;
    double sums[2]{};
    std::int64_t times[2]{};
    for (int i = 0; i < 2; ++i) {
        const int j = (i + trial + Path) & 1;
        const auto begin = Clock::now();
        sums[j] = j ? run<Path, true>(m, rows) : run<Path, false>(m, rows);
        times[j] = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - begin).count();
    }
    if (sums[0] != sums[1]) throw std::logic_error("mismatched sum");
    std::cout << Path << '\t' << trial << '\t' << rows.size() << '\t' << times[0] << '\t' << times[1]
              << '\t' << std::bit_cast<std::uint64_t>(sums[0]) << '\n';
}

int main(int argc, char** argv) {
    if (argc != 2 || !SetThreadAffinityMask(GetCurrentThread(), 1)) return 2;
    std::ifstream in(argv[1], std::ios::binary);
    Inputs rows;
    CombatFeatureVector x;
    while (in.read(reinterpret_cast<char*>(x.x.data()), sizeof(x.x))) rows.push_back(x);
    if (!in.eof() || in.gcount() || rows.empty()) return 3;
    const auto& m = default_calibrated_combat_model();
    for (const auto& row : rows) compare(m, row);
    std::cout << "path\ttrial\tn\tfull_ns\tsubset_ns\tchecksum\n";
    for (int i = 0; i < 10; ++i) {
        measure<0>(m, rows, i);
        measure<1>(m, rows, i);
        measure<2>(m, rows, i);
    }
}
