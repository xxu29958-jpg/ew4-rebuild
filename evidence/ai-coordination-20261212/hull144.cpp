// Read a constraint per line. Read-only fixed-panel trace, no game dependencies.
#include "risk_bounds.hpp"
#include <iostream>

int main() {
    using namespace ew4::search;
    int mode, n;
    std::int64_t a, b;
    while (std::cin >> mode >> n >> a >> b) {
        if (n < 1 || n > 96 || mode < 0 || mode > 2) return 2;
        std::vector<ObservationRange> items(static_cast<std::size_t>(n));
        for (auto& v : items) if (!(std::cin >> v.low)) return 3;
        for (auto& v : items) if (!(std::cin >> v.high)) return 4;
        RiskConstraints hint;
        if (mode == 1) hint = {a, b, {}};
        if (mode == 2) hint.truncated_mean = a;
        const auto bounds = bound_risk(items, hint);
        if (!bounds) {
            std::cout << "-\n";
            continue;
        }
        std::cout << bounds->lower.mean << '\t' << bounds->lower.tail << '\t' << bounds->upper.mean << '\t'
                  << bounds->upper.tail << '\t' << bounds->lower_certified_exact;
        for (int i = 0; i <= 4; ++i) {
            const RiskAdjustment adjust{.25 * i, 0, 0, 18};
            std::cout << '\t' << adjust(bounds->lower.mean, bounds->lower.tail)
                      << '\t' << adjust(bounds->upper.mean, bounds->upper.tail);
        }
        std::cout << '\n';
    }
    return std::cin.eof() && std::cout ? 0 : 5;
}
