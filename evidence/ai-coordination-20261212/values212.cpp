// Integer limits, cancellation and two separately priced visits to a common state.
#include "adversary.hpp"
#include "risk.hpp"
#include <iostream>

int main() {
    using namespace ew4::search;
    int a, b, c, d, e, f;
    double w, z;
    while (std::cin >> a >> b >> c >> d >> e >> f >> w >> z) {
        LastContinuation<int, int> memo;
        int leaf = 0, calls = 0;
        auto go = [&](int base) {
            ++calls;
            return extend_horizon(base, 4, true, w, z,
                [=](int, int& next) { next = 7; return std::optional{d}; },
                [&](int next) { leaf = next; return std::optional{e}; },
                [](int, int) { throw 1; });
        };
        auto first = memo.evaluate(4, leaf, a, go);
        leaf = 0;
        auto second = memo.evaluate(4, leaf, f, go);
        if (leaf != 7 || calls != 1 || !memo.reused() || first.score != go(a).score ||
            second.score != go(f).score) return 2;
        const auto x = counter_value(a,b,c,true), y = counter_value(a,b,c,false);
        std::cout << x.pressure << ' ' << x.recovery << ' ' << y.recovery << ' '
                  << followup_score(std::min(a,b), b, c) << ' ' << first.score << ' '
                  << second.score << ' ' << narrow_score(first.score) << ' '
                  << narrow_score(second.score) << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
