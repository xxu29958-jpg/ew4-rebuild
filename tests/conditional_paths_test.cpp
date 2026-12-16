#include "conditional_paths.hpp"

#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using Graph = ew4::algorithms::ConditionalPaths;
using Mask = Graph::Mask;
using Band = Graph::Band;

void check(bool ok) {
    if (!ok) throw std::logic_error("conditional path contract");
}

template<class F>
void invalid(F test) {
    try { test(); }
    catch (const std::invalid_argument&) { return; }
    throw std::logic_error("accepted an invalid condition");
}

void closure() {
    // Both members of the zero-cost cycle are optimal last steps even
    // though one returns to the source. The third condition has no quote.
    Graph g(5, 3, 4);
    for (int i = 0; i < 5; ++i) g.allow(i, {7, 4});
    const auto start = g.source(0, {3, 0});
    const auto quote = g.source(1, {1, 0});
    const auto later = g.source(1, {2, 3});
    const auto direct = g.edge(0, 1, {1, 0});
    const auto parallel = g.edge(0, 1, {1, 0});
    const auto detour = g.edge(0, 2, {2, 0});
    const auto merge = g.edge(2, 1, {2, 0});
    const auto cycle = g.edge(1, 0, {3, 0});
    const auto impossible = g.edge(4, 1, {7, 1});
    const auto delayed = g.edge(1, 3, {7, 2});
    const auto slow = g.edge(0, 3, {3, 4});
    const auto closed = g.edge(0, 3, std::span<const Band>{});
    check(!g.solve(24, true));
    const auto r = g.solve(25, true).value();
    check(r.at_cost(1, 0) == 3 && !r.distance(1, 2));
    check(r.at_cost(3, 2) == 3 && r.reached(4) == 0);
    check(r.last(start) == 3 && r.last(quote) == 1 && !r.last(later));
    check(r.last(direct) == 1 && r.last(parallel) == 1 && r.last(cycle) == 3);
    check(r.last(detour) == 2 && r.last(merge) == 2 && r.last(delayed) == 3);
    check(!r.last(impossible) && !r.last(slow) && !r.last(closed));
    g.source(3, {4, 0});
    const auto other = g.solve(25).value();
    check(!r.distance(3, 2) && other.distance(3, 2) == 0);
    try { (void)other.last(start); }
    catch (const std::logic_error&) { return; }
    throw std::logic_error("claimed witnesses on a cost-only query");
}

void interventions() {
    Graph g(5, 4, 8);
    for (int v : {0, 1, 3, 4}) g.allow(v, {15, 8});
    g.allow(2, {7, 4});
    g.allow(2, {8, 3});
    g.source(0, {15, 1});
    g.edge(0, 1, {15, 1});
    g.edge(1, 2, {15, 2});
    g.edge(0, 2, {15, std::numeric_limits<int>::max()});
    const auto first = g.edge(0, 3, {15, 7});
    const auto last = g.edge(2, 3, std::array{Band{5, 1}, Band{10, 2}});
    g.edge(1, 4, {6, 2});
    const auto r = g.solve(45, true).value();
    check(r.at_cost(3, 5) == 5 && r.distance(3, 1) == 6 && r.distance(3, 3) == 8);
    check(r.last(first) == 8 && r.last(last) == 7 && r.reached(2) == 7);
    check((r.reached(2) & r.reached(4)) == 6);

    // Marginal reachability in two alternatives is not simultaneous.
    Graph h(3, 2, 2);
    for (int i = 0; i < 3; ++i) h.allow(i, {3, 2});
    h.source(0, {3, 0});
    h.edge(0, 1, {1, 1});
    h.edge(0, 2, {2, 1});
    const auto s = h.solve(9).value();
    check(s.reached(1) && s.reached(2) && !(s.reached(1) & s.reached(2)));
}

void limits() {
    // One layer, 64 successive arrivals. A single visited flag per
    // vertex or replacing a word instead of merging it loses identities.
    // Run both insertion orders. One coalesces arrivals before the merge
    // vertex is popped, the other wakes it repeatedly at the same cost.
    for (bool reverse : {false, true}) {
        Graph g(67, 64, 0);
        const auto all = g.all();
        for (int i = 0; i < 67; ++i) g.allow(i, {all, 0});
        g.source(0, {all, 0});
        for (int i = 0; i < 64; ++i) {
            if (reverse) g.edge(i, i + 1, {all, 0});
            g.edge(i, 65, {Mask{1} << i, 0});
            if (!reverse) g.edge(i, i + 1, {all, 0});
        }
        auto id = g.edge(65, 66, {all, 0});
        const auto r = g.solve(67, true).value();
        check(r.reached(65) == all && r.at_cost(65, 0) == all && r.at_cost(66, 0) == all);
        check(r.last(id) == all && r.distance(66, 63) == 0);
    }

    Graph x(2, 2, 1);
    x.allow(0, {3, 0});
    x.source(0, {3, 0});
    x.edge(0, 1, {3, 0});
    check(!x.solve(4)->reached(1)); // No declared permission.
    invalid([&] { x.allow(0, {2, 0}); });
    invalid([&] { x.source(2, {1, 0}); });
    invalid([&] { x.source(0, {2, -1}); });
    invalid([&] { x.edge(-1, 1, {1, 0}); });
    invalid([&] { x.edge(0, 1, {0, 0}); });
    invalid([&] { x.edge(0, 1, {4, 0}); });
    invalid([&] { x.edge(0, 1, std::array{Band{3, 1}, Band{1, 2}}); });
    invalid([] { Graph wrong(1, 65, 2); });
    invalid([] { Graph wrong(1, 0, 1); });
    invalid([] { Graph wrong(2, 1, -1); });
    check(!Graph(3, 1, std::numeric_limits<int>::max() - 1).solve(12));
}
} // namespace

int main() {
    closure();
    interventions();
    limits();
    std::cout << "OK: all conditioned distances and equal last steps\n";
}
