// A consumer built without any game headers, weights, libraries or runtime data.
#include "queue_fit.hpp"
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
    std::array<float, 3> raw{};
    std::cout << std::setprecision(std::numeric_limits<float>::max_digits10);
    while (std::cin >> raw[0] >> raw[1] >> raw[2]) {
        const auto z = predictor.design(raw);
        const auto p = predictor.on_time.predict(z);
        const auto q = predictor.busy.predict(z);
        std::cout << p.prob << ' ' << q.mean << ' ' << q.total_std << ' ' << p.logit_std << ' '
                  << p.epistemic_prob_std << ' ' << q.epistemic_std << '\n';
    }
    return std::cin.eof() ? 0 : 3;
}
