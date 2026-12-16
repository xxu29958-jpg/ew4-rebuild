// Independent finite-state oracle and two research variants.
// Input lines: "packed <hex>" or "external <hex>". No game state.
#include "conditional_paths.hpp"
#include "network.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <deque>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using Graph = ew4::algorithms::ConditionalPaths;
using Band = Graph::Band;
using Word = Graph::Mask;
using Row = std::vector<int>;
using Rows = std::vector<Row>;
using Words = std::vector<Word>;
using Clock = std::chrono::steady_clock;
constexpr int large = std::numeric_limits<int>::max();
void require(bool ok) {
    if (!ok) throw std::logic_error("failed path identity comparison");
}
Word bit(int i) { return Word{1} << i; }

struct Problem {
    int n, k, b;
    Rows limits;
    struct Arc { int from, to; Row cost; };
    std::vector<Arc> arcs;

    Problem(int v, int w, int cap) : n(v), k(w), b(cap), limits(v, Row(w, cap)) {}
    void push(int from, int to, Row prices) {
        require(prices.size() == static_cast<std::size_t>(k));
        arcs.push_back({from, to, std::move(prices)});
    }
    std::size_t cells() const { return static_cast<std::size_t>(n) * (b + 1); }
};

struct Answer {
    Rows labels;
    Words last;
    explicit Answer(const Problem& p) : labels(p.n, Row(p.k, -1)), last(p.arcs.size()) {}
    bool operator==(const Answer&) const = default;
};

// No shortest-prefix assumption here. In each condition explore all states
// (point, amount actually paid) by number of steps, including cycles. Record
// every arrival at a point even if the state is already in the worklist.
Answer exhaustive(const Problem& p) {
    Answer r(p);
    std::vector<std::vector<std::size_t>> out(p.n + 1);
    for (std::size_t i = 0; i < p.arcs.size(); ++i) out[p.arcs[i].from + 1].push_back(i);
    Row seen(p.cells(), -1);
    std::vector<std::pair<int, int>> q;
    Row paid(p.arcs.size());
    for (int lane = 0; lane < p.k; ++lane) {
        q.clear();
        q.emplace_back(-1, 0);
        std::fill(paid.begin(), paid.end(), -1);
        for (std::size_t at = 0; at < q.size(); ++at) {
            auto [u, c] = q[at];
            for (auto i : out[u + 1]) {
                const auto& a = p.arcs[i];
                const int t = a.to, w = a.cost[lane];
                if (w < 0) continue;
                const auto total = static_cast<std::int64_t>(c) + w;
                if (total > p.b || total > p.limits[t][lane]) continue;
                const int next = static_cast<int>(total);
                if (paid[i] < 0 || next < paid[i]) paid[i] = next;
                auto& mark = seen[static_cast<std::size_t>(next) * p.n + t];
                if (mark == lane) continue;
                mark = lane;
                q.emplace_back(t, next);
                int& d = r.labels[t][lane];
                if (d < 0 || next < d) d = next;
            }
        }
        for (std::size_t i = 0; i < p.arcs.size(); ++i)
            if (paid[i] >= 0 && paid[i] == r.labels[p.arcs[i].to][lane]) r.last[i] |= bit(lane);
    }
    return r;
}

std::vector<Band> group(const Row& values) {
    std::vector<Band> bands;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (values[i] < 0) continue;
        const Word mask = Word{1} << i;
        const auto found = std::find_if(bands.begin(), bands.end(),
            [&](Band x) { return x.cost == values[i]; });
        if (found == bands.end()) bands.push_back({mask, values[i]});
        else found->conditions |= mask;
    }
    return bands;
}

struct Input {
    struct Move { int to; Band band; };
    std::vector<std::vector<Move>> out;
    std::vector<Move> offers;
    std::vector<Words> open;
    int max_step = 0;
    explicit Input(const Problem& p)
        : out(p.n), open(p.b + 1, Words(p.n)) {
        for (int v = 0; v < p.n; ++v)
            for (int k = 0; k < p.k; ++k)
                for (int c = 0; c <= p.b && c <= p.limits[v][k]; ++c)
                    open[c][v] |= bit(k);
        for (const auto& a : p.arcs) {
            for (auto b : group(a.cost)) {
                if (b.cost > p.b) continue;
                if (a.from < 0) offers.push_back({a.to, b});
                else {
                    out[a.from].push_back({a.to, b});
                    max_step = std::max(max_step, b.cost);
                }
            }
        }
    }
};

void record(Row& r, Word lanes, int c) {
    while (lanes) {
        r[std::countr_zero(lanes)] = c;
        lanes &= lanes - 1;
    }
}

// Explicitly test for a real predecessor. A cost of -1 is not a paid prefix.
void witness(Answer& r, const Problem& p) {
    for (std::size_t i = 0; i < p.arcs.size(); ++i) {
        const auto& a = p.arcs[i];
        for (int k = 0; k < p.k; ++k) {
            const int w = a.cost[k], d = r.labels[a.to][k];
            const int before = a.from < 0 ? 0 : r.labels[a.from][k];
            if (d >= 0 && before >= 0 && w >= 0 && d - before == w) r.last[i] |= bit(k);
        }
    }
}

// First submission. Append everything, including same-layer arrivals.
Answer events(const Problem& p) {
    Answer r(p);
    Input g(p);
    Words known(p.n);
    std::vector<std::vector<std::pair<int, Word>>> q(p.b + 1);
    for (auto [v, price] : g.offers) q[price.cost].emplace_back(v, price.conditions);
    for (int c = 0; c <= p.b; ++c) {
        for (std::size_t j = 0; j < q[c].size(); ++j) {
            auto [u, set] = q[c][j];
            Word m = set & g.open[c][u] & ~known[u];
            if (!m) continue;
            known[u] |= m;
            record(r.labels[u], m, c);
            for (auto [v, price] : g.out[u]) {
                const Word extra = m & price.conditions;
                if (extra && price.cost <= p.b - c) q[c + price.cost].emplace_back(v, extra);
            }
        }
    }
    witness(r, p);
    return r;
}

// Second submission. Delayed quotes are kept outside the circular queue.
// Include every vertex as a target, no sparse-edge optimization.
Answer ring(const Problem& p) {
    Answer r(p);
    Input g(p);
    const int period = g.max_step + 1;
    std::vector<Words> pending(period, Words(p.n));
    Words known(p.n), wake(p.n), layer(p.n);
    std::deque<int> q;
    for (int c = 0; c <= p.b; ++c) {
        auto admit = [&](int v, Word lanes) {
            const Word m = lanes & g.open[c][v] & ~known[v];
            if (!m) return;
            if (!wake[v]) q.push_back(v);
            wake[v] |= m;
            known[v] |= m;
            layer[v] |= m;
        };
        for (auto [v, price] : g.offers)
            if (price.cost == c) admit(v, price.conditions);
        for (int i = 0; i < p.n; ++i)
            admit(i, std::exchange(pending[c % period][i], Word{}));
        while (!q.empty()) {
            const auto u = q.front();
            q.pop_front();
            const auto now = std::exchange(wake[u], Word{});
            for (auto [v, price] : g.out[u])
                if (!price.cost) admit(v, now & price.conditions);
        }
        for (int i = 0; i < p.n; ++i) {
            const auto m = std::exchange(layer[i], Word{});
            if (!m) continue;
            record(r.labels[i], m, c);
            for (auto [v, price] : g.out[i])
                if (price.cost && price.cost <= p.b - c)
                    pending[(c + price.cost) % period][v] |= price.conditions & m;
        }
    }
    witness(r, p);
    return r;
}

// Transfer the same full problem through the proposed reusable interface.
Answer combined(const Problem& p) {
    Graph graph(p.n, p.k, p.b);
    for (int v = 0; v < p.n; ++v)
        for (auto band : group(p.limits[v])) graph.allow(v, band);
    std::size_t expected = 0;
    for (const auto& a : p.arcs) {
        const auto prices = group(a.cost);
        auto id = a.from < 0 ? graph.source(a.to, prices) : graph.edge(a.from, a.to, prices);
        require(id == expected++);
    }
    require(!graph.solve(p.cells() - 1, true));
    const auto x = graph.solve(p.cells(), true).value();
    Answer r(p);
    for (int v = 0; v < p.n; ++v) {
        Word seen{};
        for (int c = 0; c <= p.b; ++c) {
            auto m = x.at_cost(v, c);
            require(!(seen & m));
            seen |= m;
            record(r.labels[v], m, c);
        }
        require(seen == x.reached(v));
        for (int k = 0; k < p.k; ++k)
            require(x.distance(v, k).value_or(-1) == r.labels[v][k]);
    }
    for (std::size_t i = 0; i < p.arcs.size(); ++i) r.last[i] = x.last(i);
    return r;
}

struct Random {
    Word state = 5381;
    explicit Random(const std::string& seed) {
        for (unsigned char c : seed) state = state * 33 + c;
    }
    int operator()(int upper) {
        state += 0x9e3779b97f4a7c15ULL;
        Word z = state;
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return static_cast<int>((z ^ (z >> 31)) % static_cast<Word>(upper));
    }
};

Problem varied(Random& rnd) {
    const int n = 1 + rnd(14);
    const int width = rnd(4) ? 1 + rnd(64) : 64;
    const int b = rnd(14);
    Problem p(n, width, b);
    for (auto& limit : p.limits)
        for (auto& cap : limit)
            if (!rnd(4)) cap = rnd(b + 4) - 1;
    auto price = [&]() {
        switch (rnd(9)) {
        case 0: return -1;
        case 1: return large;
        case 2: case 3: return 0;
        default: return rnd(b + 3);
        }
    };
    const int desc = rnd(7);
    auto add = [&](int from) {
        const int to = rnd(n);
        Row costs(width, price());
        for (auto& c : costs) if (rnd(7) < desc) c = price();
        p.push(from, to, costs);
        if (!rnd(8)) p.push(from, to, costs);
    };
    const int sources = rnd(n + 3), links = rnd(4 * n + 1);
    for (int j = 0; j < sources; ++j) add(-1);
    for (int j = 0; j < links; ++j) add(rnd(n));
    return p;
}

// Real directed roads. A whole condition jointly describes multiple
// incoming closures, delays and latest arrival times. Lane 0 is untouched.
Problem traffic(const dispatch::Network& network, int origin, Random& rnd) {
    constexpr int n = dispatch::stops;
    constexpr int width = 32;
    Problem p(n, width, (n - 1) * dispatch::road_limit);
    Row queue(width), blocked(width), delay(width);
    for (int k = 1; k < width; ++k) {
        queue[k] = rnd(n);
        blocked[k] = rnd(n + 2);
        delay[k] = 1 + rnd(9);
        auto& deadlines = p.limits[rnd(n)];
        deadlines[k] = rnd(14);
    }
    p.push(-1, origin, Row(width, 0));
    for (int u = 0; u < n; ++u)
        network.expand(u, [&](int v, int w) {
            Row minutes(width, w);
            for (int k = 1; k < width; ++k) {
                if (v == blocked[k]) minutes[k] = -1;
                else if (u == queue[k]) minutes[k] += delay[k];
            }
            p.push(u, v, std::move(minutes));
        });
    return p;
}

struct Tally {
    Word runs{}, cells{}, exact{}, lost{}, arcs{}, steps{}, ties{}, shared{}, scalar_trap{};
    Word road_pairs{}, available{}, changed{}, missed{}, mismatch{}, phantom{}, choice{};
    std::array<double, 4> ms{};

    Answer check(const Problem& p) {
        ++runs;
        auto timed = [&](int i, auto f) {
            const auto t = Clock::now();
            auto result = f(p);
            ms[i] += std::chrono::duration<double, std::milli>(Clock::now() - t).count();
            return result;
        };
        auto ref = timed(0, exhaustive);
        require(ref == timed(1, events));
        require(ref == timed(2, ring));
        require(ref == timed(3, combined));

        cells += static_cast<Word>(p.n) * p.k;
        arcs += static_cast<Word>(p.arcs.size()) * p.k;
        std::vector<Word> arrived(p.n), several(p.n);
        for (std::size_t i = 0; i < p.arcs.size(); ++i) {
            const auto& a = p.arcs[i];
            const Word w = ref.last[i];
            steps += std::popcount(w);
            several[a.to] |= w & arrived[a.to];
            arrived[a.to] |= w;
            if (a.from < 0) continue;
            for (int k = 0; k < p.k; ++k) {
                const int price = a.cost[k], d = ref.labels[a.to][k];
                if (price > 0 && d >= 0 && ref.labels[a.from][k] < 0 && price - 1 == d)
                    ++scalar_trap;
            }
        }
        for (int v = 0; v < p.n; ++v) {
            ties += std::popcount(several[v]);
            for (int k = 0; k < p.k; ++k) {
                const bool reached = ref.labels[v][k] >= 0;
                require(reached == bool(arrived[v] & bit(k)));
                if (reached) ++exact;
                else ++lost;
            }
            for (int u = 0; u < v; ++u) {
                if (arrived[u] & arrived[v]) ++shared;
                else if (arrived[u] && arrived[v]) ++phantom;
            }
        }
        return ref;
    }

    void permute(Problem p, Answer original) {
        std::reverse(p.arcs.begin(), p.arcs.end());
        std::reverse(original.last.begin(), original.last.end());
        for (auto& limit : p.limits) std::reverse(limit.begin(), limit.end());
        for (auto& a : p.arcs) std::reverse(a.cost.begin(), a.cost.end());
        for (auto& label : original.labels) std::reverse(label.begin(), label.end());
        for (auto& w : original.last) {
            Word inv{};
            for (int j = 0; j < p.k; ++j) if (w & bit(j)) inv |= bit(p.k - j - 1);
            w = inv;
        }
        require(original == combined(p));
    }

    void roads(const dispatch::Network& g, Random& rnd) {
        for (int u = 0; u < dispatch::stops; ++u) {
            auto p = traffic(g, u, rnd);
            const auto a = check(p);
            for (int v = 0; v < p.n; ++v) {
                const int base = g.minutes(u, v);
                require(base == a.labels[v][0]);
                ++road_pairs;
                for (int k = 1; k < p.k; ++k) {
                    const int d = a.labels[v][k];
                    if (d >= 0) {
                        require(d >= base);
                        ++available;
                        if (d > base) ++changed;
                    } else ++missed;
                }
            }
            // Separate illustrative service decision with the option to
            // decline. Ties are retained, including an on-time break-even.
            Row fees(p.n);
            for (auto& v : fees) v = rnd(21) - 2;
            auto winners = [&](int lane, bool ignore_delays) {
                int best = 0;
                Word top = bit(p.n);
                for (int v = 0; v < p.n; ++v) {
                    const int d = a.labels[v][lane];
                    if (u == v || d < 0) continue;
                    const int value = fees[v] - (ignore_delays ? g.minutes(u, v) : d);
                    if (value > best) { best = value; top = 0; }
                    if (value == best) top |= bit(v);
                }
                return top;
            };
            for (int k = 1; k < p.k; ++k) {
                ++choice;
                mismatch += winners(k, false) != winners(k, true);
            }
        }
    }

    void print(const char* title) const {
        std::cout << title << ' ' << runs << ' ' << cells << ' ' << exact << ' ' << lost
                  << ' ' << arcs << ' ' << steps << ' ' << ties << ' ' << shared << ' ' << phantom
                  << ' ' << scalar_trap << ' ' << road_pairs << ' ' << available << ' ' << changed
                  << ' ' << missed << ' ' << choice << ' ' << mismatch << std::fixed << std::setprecision(3);
        for (auto v : ms) std::cout << ' ' << v;
        std::cout << '\n';
    }
};
} // namespace

int main(int argc, char** argv) try {
    if (argc != 2) return 2;
    const auto networks = dispatch::read_networks(argv[1]);
    require(!networks.empty());
    Tally graphs, roads;
    std::string type, seed;
    while (std::cin >> type) {
        require(bool(std::cin >> seed));
        Random rnd(seed);
        if (type == "packed") {
            auto p = varied(rnd);
            auto a = graphs.check(p);
            graphs.permute(std::move(p), std::move(a));
        } else if (type == "external") {
            for (const auto& g : networks) roads.roads(g, rnd);
        } else return 3;
    }
    require(std::cin.eof() && graphs.runs && roads.runs);
    std::cout << "suite graphs labels reached absent arc_lanes witnesses ties joint marginal_only "
                 "bad_sentinel roads accessible longer missed choices changed_top "
                 "oracle_ms events_ms ring_ms combined_ms\n";
    graphs.print("graphs");
    roads.print("traffic");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
