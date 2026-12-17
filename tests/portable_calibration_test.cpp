// A consumer built without any game headers, weights, libraries or runtime data.
#include "queue_fit.hpp"
#include <algorithm>
#include <bit>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>

int main() {
    using namespace queue_fit;
    static_assert(schema == "queue.v1");
    static_assert(features == std::array<std::string_view, 3>{"arrival", "service", "slack"});
    static_assert(ew4::algorithms::packed_size<4> == 10);
    static_assert(predictor.on_time.fitted && predictor.busy.fitted);
    const auto saturated = predictor.design({std::numeric_limits<float>::quiet_NaN(), 1.e20f, -1.e20f});
    if (saturated != std::array<float, 4>{1, 0, 12, -12}) return 2;
    const auto tiny = ew4::algorithms::standardize<3>(
        {std::numeric_limits<float>::quiet_NaN(), 4, -21}, {1, 2, 3}, {1e-6f, 1e-7f, .5f});
    if (tiny != std::array<float, 4>{1, 0, 2, -12}) return 4;
    auto bits = [](float x) { return std::bit_cast<std::uint32_t>(x); };
    ew4::algorithms::BayesianRidgeHead<4> head{};
    const std::array<float, 4> x{1.f, -2.f, 3.f, 0.f};
    for (const bool ready : {false, true}) {
        head.fitted = ready;
        for (const bool clip : {false, true}) {
            for (const float w : {-3.f, -0.f, 0.f, 0.125f, 1.f, 2.f}) {
                head.weights[0] = w;
                const auto mean = head.predict_mean(x, clip);
                if (bits(mean) != bits(head.predict(x, clip).mean)) return 5;
                if (mean != (ready ? (clip ? std::clamp(w, 0.f, 1.f) : w) : 0.f)) return 6;
            }
        }
    }
    std::array<float, 3> raw{};
    std::cout << std::setprecision(std::numeric_limits<float>::max_digits10);
    while (std::cin >> raw[0] >> raw[1] >> raw[2]) {
        const auto z = predictor.design(raw);
        const auto p = predictor.on_time.predict(z);
        const auto q = predictor.busy.predict(z);
        if (bits(q.mean) != bits(predictor.busy.predict_mean(z))) return 7;
        std::cout << p.prob << ' ' << q.mean << ' ' << q.total_std << ' ' << p.logit_std << ' '
                  << p.epistemic_prob_std << ' ' << q.epistemic_std << '\n';
    }
    return std::cin.eof() ? 0 : 3;
}
