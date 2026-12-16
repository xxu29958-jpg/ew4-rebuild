#pragma once

#include "planner.hpp"

#include <array>
#include <iostream>
#include <stdexcept>

namespace dispatch::comparison {

inline void check(bool ok, const char* message) {
    if (!ok) throw std::logic_error(message);
}

inline World apply(const Network& g, World w, const Decision& d) {
    const auto paid = w.market.firms[d.side].paid;
    check(submit(g, w, d.order()) == Status::accepted && w.market.firms[d.side].paid == paid + d.winner().bill &&
          audit(w.market).empty(), "illegal or unbalanced dispatch");
    return w;
}

// Apply the changed order once. Both continuations then use the original
// policy and stop at the actual end of this market.
using Result = std::array<Firm, 2>;
inline Result finish(const Network& g, World w, const Decision& choice, Policy policy) {
    w = apply(g, w, choice);
    while (!w.market.finished()) {
        const auto d = decide(g, view(g, w), policy);
        w = apply(g, w, d);
    }
    return {w.market.firms[choice.side], w.market.firms[1 - choice.side]};
}

struct Effects {
    int changed{}, gains{}, losses{};
    std::array<int, 2> net{}, served{}, late{}, beaten{};
    void add(const Result& prior, const Result& next) {
        ++changed;
        int diff = 0;
        for (int i = 0; i < 2; ++i) {
            const int profit = next[i].profit() - prior[i].profit();
            diff += i ? -profit : profit;
            net[i] += profit;
            served[i] += next[i].served - prior[i].served;
            late[i] += next[i].late - prior[i].late;
            beaten[i] += next[i].beaten - prior[i].beaten;
        }
        gains += diff > 0;
        losses += diff < 0;
    }
    void print(const char* name) const {
        std::cout << name << " switches " << changed << " gains " << gains << " losses " << losses;
        for (int i = 0; i < 2; ++i)
            std::cout << (i ? " other " : " chooser ") << net[i] << ' ' << served[i] << ' '
                      << late[i] << ' ' << beaten[i];
        std::cout << '\n';
    }
};

} // namespace dispatch::comparison
