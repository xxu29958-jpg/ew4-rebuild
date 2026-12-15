// Compile with a separately frozen copy of the old risk.hpp as before-risk.hpp.
#include "risk.hpp"
#define ew4 reference_version
#include "before-risk.hpp"
#undef ew4

#include <iostream>

int main() {
    int mean, tail, fee;
    std::int64_t rows = 0, trials = 0;
    while (std::cin >> mean >> tail >> fee) {
        // Never execute overflowing arithmetic in the reference path.
        if (mean < -100000 || mean > 100000 || tail < -100000 || tail > 100000 || fee < 0 || fee > 10000)
            return 2;
        ++rows;
        for (const double w : {0., .15, .16, .205, .25, .295, .34, .385, .4, .5, 1.}) {
            for (int info = 0; info <= 20; ++info) {
                const reference_version::search::RiskAdjustment before{w, fee, info, 18};
                const ew4::search::RiskAdjustment after{w, fee, info, 18};
                const auto value = before(mean, tail);
                if (value != after(mean, tail) || value != after.wide_score(mean, tail)) return 3;
                ++trials;
            }
        }
    }
    std::cout << rows << ' ' << trials << '\n';
    return rows && std::cin.eof() ? 0 : 4;
}
