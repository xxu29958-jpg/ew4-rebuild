#include "graph.hpp"
#include "partition.hpp"
#include "random.hpp"
#include "wavefront.hpp"

#include <iostream>
#include <stdexcept>

namespace {
using namespace ew4::algorithms;
void require(bool ok) {
    if (!ok) throw std::runtime_error("graph result differs from reference");
}

constexpr int N = 12;
constexpr int inf = 10000;
using Matrix = std::array<std::array<int, N>, N>;
struct Route {
    int distance = -1;
    int parent = -1;
    int hops = 0;
};

Matrix closure(Matrix d, int count) {
    for (int k = 0; k < count; ++k)
        for (int i = 0; i < count; ++i)
            for (int j = 0; j < count; ++j)
                d[i][j] = std::min(d[i][j], d[i][k] + d[k][j]);
    return d;
}

void paths() {
    SplitMix64 rng{435302};
    BoundedDistances scratch;
    int pairs = 0, directed = 0, tied = 0;
    for (int test = 0; test < 384; ++test) {
        // Reuse on growing, shrinking and same-size different graphs.
        const int n = 2 + rng.next_int(N - 1);
        Matrix cost{}, mutual{}, hops{};
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j)
                cost[i][j] = i == j ? 0 : (rng.chance(23) ? 1 + rng.next_int(9) : inf);
        for (int i = 0; i < n; ++i) {
            for (int j = 0; j < n; ++j) {
                mutual[i][j] = std::max(cost[i][j], cost[j][i]);
                hops[i][j] = i == j ? 0 : (cost[i][j] < inf ? 1 : inf);
            }
        }
        const auto best = closure(cost, n), undirected = closure(mutual, n), steps = closure(hops, n);
        const auto enabled = [](int) { return true; };
        auto labels = components(n, enabled, [&](int i, auto offer) {
            for (int j = 0; j < n; ++j) if (mutual[i][j] < inf) offer(j);
        }, n);
        auto expand = [&](int i, auto offer) {
            for (int j = 0; j < n; ++j) if (i != j && cost[i][j] < inf) offer(j);
        };
        for (int s = 0; s < n; ++s) {
            const int budget = rng.next_int(31);
            const auto limit = static_cast<std::size_t>(rng.next_int(n + 1));
            auto routes = scratch.calculate(n, s, budget, limit, [&](int i, auto offer) {
                for (int j = 0; j < n; ++j) if (i != j && cost[i][j] < inf) offer(j, cost[i][j]);
            });
            std::vector<std::pair<int, int>> expected;
            for (int j = 0; j < n; ++j) if (best[s][j] <= budget) expected.emplace_back(best[s][j], j);
            std::sort(expected.begin(), expected.end());
            require(routes.size() == std::min(limit, expected.size()));
            for (std::size_t j = 0; j < routes.size(); ++j) {
                const auto [v, d] = routes[j];
                require(expected[j] == std::pair{d, v});
            }
            const auto signal = propagate_max<5>(n, [&](auto seed) { seed(s, 4); seed(0, 2); }, expand);
            std::array<Route, N> to{};
            require(reverse_dial<9>(to, n, s, [&](int v, auto offer) {
                for (int i = 0; i < n; ++i) if (v != i && cost[i][v] < inf)
                    offer(i, cost[i][v], [](Route& a, const Route& b) { a.hops = b.hops + 1; });
            }, [](int v) { return -v; }, [](int, int) {}));
            for (int t = 0; t < n; ++t) {
                ++pairs;
                directed += (best[s][t] == inf) != (best[t][s] == inf);
                require((labels[s] == labels[t]) == (undirected[s][t] < inf));
                require(any_reachable(n, {&s, 1}, enabled, expand, [&](int v) { return v == t; }) ==
                        (best[s][t] < inf));
                require(signal[t] == std::max({0, 4 - steps[s][t], 2 - steps[0][t]}));
                require(to[t].distance == (best[t][s] == inf ? -1 : best[t][s]));
                int chosen = -1;
                if (s != t && best[t][s] < inf) {
                    for (int j = 0; j < n; ++j) {
                        if (j != t && cost[t][j] + best[j][s] == best[t][s]) {
                            tied += chosen >= 0;
                            chosen = j;
                        }
                    }
                    require(to[t].hops >= 1 && to[t].hops < n);
                }
                require(to[t].parent == chosen);
            }
        }
    }
    require(tied > 0 && directed > 0);
    std::cout << pairs << " vertex pairs, " << directed << " asymmetric pairs, " << tied << " ties\n";
    std::array<Route, 2> invalid{};
    require(!reverse_dial<2>(invalid, 2, 0,
        [](int, auto offer) { offer(1, 3, [](Route&, const Route&) {}); },
        [](int v) { return v; }, [](int, int) {}));
}

void regions() {
    Marks marks;
    marks.reset(7);
    std::vector<std::pair<int, int>> queue;
    const std::array seeds{-1, 0, 0, 6};
    mark_radius(marks, queue, seeds, 2, [](int v, auto offer) { offer(v - 1); offer(v + 1); });
    require(queue.size() == 6 && !marks.contains(3) && marks.contains(4));
    marks.reset(3);
    marks.reset(7);
    require(!marks.contains(4));

    auto metric = [](int x, int y) { return std::abs(x - y); };
    std::array<WeightedSite, 5> sample{{{3, 1, 7}, {1, 1, 1}, {14, 1, 1}, {16, 1, 2}, {20, 1, 7}}};
    auto part = two_medoids(sample, 8, metric);
    require(part.split && !part.separated() && part.centers == std::array{3, 20});
    require(!two_medoids(sample, 17, metric).split);
    sample = {{{10, 8, 4}, {9, 8, 4}, {0, 0, 7}, {2, 7, 8}, {3, -1, 12}}};
    part = two_medoids(sample, 100, metric);
    require(part.split && part.separated() && part.centers == std::array{2, 10});
    require(part.nearest(10, 7, metric) == 0 && part.nearest(6, -1, metric) == 0);
    require(part.nearest(0, 8, metric) == 1);
    const auto gain = potential_delta(2, 3, std::array{1, 2}, std::array{3, 4}, std::array{6, 2},
                                      [](int v) { return 2 * v; });
    require(gain == -6 && scaled_rank(7, 3, 3, 16, gain) == 330);
}
} // namespace

int main() {
    paths();
    regions();
}
