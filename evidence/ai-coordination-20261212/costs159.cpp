// Verify both endpoints against the actual native blend and its floating law.
#include "risk.hpp"
#include <iostream>
#include <stdexcept>
#include <utility>
using namespace ew4::search;

int main() try {
    int count, base, lead, n, d, fee, credit, id, last;
    int checks = 0, different = 0, ambiguous = 0;
    while (std::cin >> count >> base >> lead >> n >> d >> fee >> credit >> id >> last) {
        if (count < 1 || count > 96 || id < 0 || id >= count || d < 1 || d > 96 ||
            last < 0 || last >= 1'000'000) throw std::invalid_argument("cost input");
        std::vector<int> outcomes(count);
        for (int& y : outcomes)
            if (!(std::cin >> y) || y < -1'000'000 || y > 1'000'000)
                throw std::invalid_argument("incomplete or unbounded observation");

        // The observed rational risk ratios are small. Check possible
        // non-reduced representations as well to detect boundary ambiguity.
        constexpr TailPreference blend{0.25, 0.045, 0.15, 0.4};
        int low = -1, high = -1;
        for (int m = 1; m <= 96/d; ++m) {
            auto w = blend.weight(n*m, d*m);
            if (m != 1 && w == blend.weight(n, d)) continue;
            RiskAdjustment rule{w, fee, credit, 18};
            const auto value = [&](int cost) {
                auto v = outcomes;
                v[id] -= cost;
                return summarize_risk(std::move(v), rule).total_score;
            };
            if (value(0) != lead || lead < base) throw std::logic_error("different starting decision");
            int cap = last;
            while (cap && value(cap) < base) --cap;
            while (cap < 1'000'000 && value(cap+1) >= base) ++cap;
            if (cap >= 1'000'000 || value(cap) < base || value(cap+1) >= base)
                throw std::logic_error("non-monotone cost or missing endpoint");
            if (low == -1) low = high = cap;
            low = std::min(low, cap);
            high = std::max(high, cap);
        }
        ++checks;
        different += low != last || high != last;
        ambiguous += low != high;
    }
    if (!std::cin.eof() || !checks) return 2;
    std::cout << checks << ' ' << different << ' ' << ambiguous << '\n';
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
