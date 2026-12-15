#include "distance_snapshot.hpp"

#include <array>
#include <iostream>
#include <limits>
#include <string>
#include <utility>

namespace {
using View = ew4::algorithms::DistanceSnapshot<std::string>;
using Edges = std::vector<View::Edge>;
using Costs = std::vector<View::Change>;

void check(bool ok) {
    if (!ok) throw std::logic_error("invalid distance update");
}
template<class F> void reject(F fn) {
    try { fn(); } catch (const std::invalid_argument&) { return; }
    throw std::logic_error("invalid change admitted");
}

// Synchronous relaxation. Deliberately does not inspect any parent, cut,
// reverse adjacency, or distance supplied by the implementation under test.
std::vector<int> oracle(int n, const View::Context& ctx, Edges edges,
                        const std::vector<int>& blocked, const Costs& edits) {
    for (auto [id, cost] : edits) edges.at(id).cost = cost;
    std::vector<int> out(n, -1);
    out.at(ctx.source) = 0;
    for (int i = 1; i < n; ++i) {
        const auto previous = out;
        for (const auto& [from, to, charge] : edges) {
            if (charge < 0 || previous[from] < 0 || charge > ctx.budget - previous[from]) continue;
            if (std::find(blocked.begin(), blocked.end(), to) != blocked.end()) continue;
            const int dist = previous[from] + charge;
            if (out[to] < 0 || dist < out[to]) out[to] = dist;
        }
    }
    return out;
}

void cases() {
    constexpr int n = 5;
    const Edges edges{{0,1,1},{0,2,2},{1,2,0},{2,1,0},{1,3,2},{2,3,2},
                      {0,2,1},{3,4,-1},{4,2,0},{0,3,5},{2,2,0}};
    for (int budget = 0; budget <= 5; ++budget) {
        const View::Context ctx{"one", 0, budget};
        View g(ctx, n, edges);
        const auto original = oracle(n, ctx, edges, {}, {});
        check(original == g.base().distance);
        for (int bits = 0; bits < 16; ++bits) {
            std::vector<int> blocked;
            for (int k = 0; k < n-1; ++k)
                if (bits & (1 << k)) blocked.push_back(k+1);
            for (int u : {-1, 0, 1, 3}) for (int v : {-1, 0, 1, 4}) for (int w : {-1, 0, 1, 2}) {
                const Costs patch{{0,u},{6,v},{7,w},{3,v},{9,w}};
                auto repaired = g.revise(ctx, blocked, patch);
                check(repaired && repaired->distance == oracle(n, ctx, edges, blocked, patch));
                check(repaired->settled <= n);
            }
        }
        check(g.base().distance == original && g.revise(ctx, {})->distance == original);
        check(!g.revise({"other",0,budget}, {}) && !g.revise({"one",1,budget}, {}));
        check(!g.revise({"one",0,budget+1}, {}));
        reject([&] { (void)g.revise(ctx, std::array{0}); });
        reject([&] { (void)g.revise(ctx, std::array{3,3}); });
        reject([&] { (void)g.revise(ctx, std::array{-1}); });
        reject([&] { (void)g.revise(ctx, {}, Costs{{1,0},{1,0}}); });
        reject([&] { (void)g.revise(ctx, {}, Costs{{edges.size(),1}}); });
        reject([&] { (void)g.revise(ctx, {}, Costs{{1,-2}}); });
        reject([&] { View bad(ctx,n,{{0,n,1}}); });
        reject([&] { View bad(ctx,n,{{0,1,-2}}); });
    }
}

void boundaries() {
    constexpr int last = std::numeric_limits<int>::max();
    const View::Context ctx{"one", 0, last};
    const View g(ctx, 4, {{0,1,last},{1,2,1},{1,3,-1},{2,3,1}});
    check(g.base().distance == std::vector<int>({0,last,-1,-1}));
    check(g.revise(ctx, {}, Costs{{1,0}})->distance == std::vector<int>({0,last,last,-1}));
    check(g.revise(ctx, {}, Costs{{2,0}})->distance == std::vector<int>({0,last,-1,last}));
    check(g.revise(ctx, std::array{1})->distance == std::vector<int>({0,-1,-1,-1}));
    const View::Context empty{"zero",0,0};
    check(View(empty,1,{}).base().distance == std::vector<int>({0}));
    const View parallel(ctx,4,{{0,1,1},{0,2,1},{1,3,1},{2,3,1}});
    for (int k : {1,2}) check(parallel.revise(ctx, std::array{k})->distance[3] == 2);
    check(parallel.revise(ctx, std::array{1,2})->distance[3] == -1);
}
}

int main() try {
    cases();
    boundaries();
    std::cout << "6,144 mixed changes, independent distances and boundaries OK\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
