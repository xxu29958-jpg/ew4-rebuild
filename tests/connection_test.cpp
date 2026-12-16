#include "connection.hpp"

#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {
struct Edge {
    int from, to, cost;
};

struct Trial {
    std::vector<Edge> edges;
    std::array<int, 6> caps{5, 5, 5, 5, 5, 5};
    std::array<int, 6> price{0, -1, -1, -1, -1, -1};

    std::optional<bool> query(int target, int work = 6, int interrupt = -1, int slots = 6) const {
        return ew4::algorithms::has_connection<5, 6>(
            target, work, [=](int v) { return slots == 6 ? v : v % slots; },
            [&](int v) { return caps.at(v); },
            [&](int v) -> std::optional<int> {
                if (price.at(v) < 0) return {};
                return price.at(v);
            },
            [&](int v, auto offer) {
                if (v == interrupt) return false;
                for (auto e : edges) if (e.to == v) offer(e.from, e.cost);
                return true;
            });
    }
};

void check(bool ok) {
    if (!ok) throw std::logic_error("conditional access");
}

void amendments() {
    // Both methods initially see the same last two vertices. Lowering
    // the terminal fee brings an unseen upstream difference into scope.
    Trial a{{{0, 1, 1}, {1, 2, 3}, {2, 3, 3}}};
    auto b = a;
    b.edges.front().cost = 2;
    check(a.query(3) == false && b.query(3) == false);
    a.edges.back().cost = b.edges.back().cost = 1;
    check(a.query(3) == true && b.query(3) == false);
    b.price[1] = 1;
    check(b.query(3) == true);
    b.caps[1] = 0;
    check(b.query(3) == false);
    b.price[3] = 5;
    check(b.query(3) == true);
    b.caps[3] = 4;
    check(b.query(3) == false);
}

void bands() {
    // 1, 2 and 3 share a band. Improve the middle, tail and head.
    Trial a{{{1, 5, 5}, {2, 5, 5}, {3, 5, 5}, {4, 5, 1},
             {2, 4, 2}, {1, 4, 2}, {3, 4, 1}, {0, 2, 2}, {2, 2, 1},
             {0, 5, std::numeric_limits<int>::max()}, {0, 2, 4}}};
    check(a.query(5) == true);
    a.caps[2] = 1;
    check(a.query(5) == false);
    a.price[2] = 1;
    check(a.query(5) == true);
    a.edges.push_back({0, 5, 0});
    check(!a.query(5).has_value());
    Trial b{{{0, 1, 1}, {1, 2, 1}}};
    check(!b.query(2, 0) && !b.query(2, 2) && !b.query(2, 6, 1));
    check(!b.query(2, 6, -1, 2) && !b.query(6));
    check(b.query(2, 3) == true);
    b.price[0] = 4;
    check(b.query(2) == false);
    b.caps[2] = -1;
    check(!b.query(2));
}

void dependence() {
    // The two observations have the same individual possibilities.
    // They disagree on whether both targets can be reached together.
    Trial neither{}, both{{{0, 1, 1}, {0, 2, 1}}};
    Trial left{{{0, 1, 1}}}, right{{{0, 2, 1}}};
    const auto joint = [](const Trial& x) { return x.query(1).value() && x.query(2).value(); };
    check(joint(both) && !joint(neither) && !joint(left) && !joint(right));
    // Every realization has a path, but the route cannot be chosen
    // before the gate is observed. An automatic service can still run.
    Trial first{{{0, 1, 1}, {0, 2, 1}, {1, 3, 1}}};
    Trial second{{{0, 1, 1}, {0, 2, 1}, {2, 3, 1}}};
    check(first.query(3) == true && second.query(3) == true && both.query(3) == false);
}
} // namespace

int main() {
    using ew4::algorithms::possible_interior_effect;
    static_assert(!possible_interior_effect(1, 1, 1, 1));
    static_assert(possible_interior_effect(2, 2, 2, 1));
    static_assert(!possible_interior_effect(2, 2, 3, 1));
    static_assert(possible_interior_effect(-1, 0, 0, 0));
    static_assert(!possible_interior_effect(5, 3, 3, 0));
    static_assert(!possible_interior_effect(5, INT32_MAX, INT32_MAX, 0));
    amendments();
    bands();
    dependence();
    std::cout << "OK: reverse allowances, scoped amendments and dependent gates\n";
}
