#include "itinerary.hpp"
#include "random.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
using namespace ew4::algorithms;

void check(bool ok) {
    if (!ok) throw std::runtime_error("ordered delivery path mismatch");
}

struct Road { int to, energy; bool outage = false; };

// Electric couriers can cross a junction, but recharge only at an open
// depot. A temporary outage consumes all available charge for that trip.
struct Fleet {
    std::vector<std::vector<Road>> roads;
    std::vector<int> allowance;
    OrderedLeg traversal;
    PeriodPaths::Workspace scratch;
    std::vector<LegLabel> labels;
    explicit Fleet(int size, int energy) : roads(size), allowance(size, energy) {}
    static LegLabel inspect(LegLabel x) { return x; }
    bool stop(int v) const { return allowance[v] > 0; }
    bool leg(int from, std::size_t capacity, bool prune = true) {
        return traversal.run(int(roads.size()), from, allowance[from], capacity, prune, labels, inspect,
            [](LegLabel r, int) { return r; }, [&](LegLabel x, bool first, auto emit) {
                for (const auto& road : roads[x.vertex]) {
                    emit(road.to, [&]() -> std::optional<int> {
                        if (road.outage) return first ? std::optional<int>(0) : std::nullopt;
                        if (road.energy < 0 || road.energy > x.remaining) return {};
                        return x.remaining - road.energy;
                    });
                }
            });
    }
    void advance(PeriodPaths& result) {
        result.advance([&](int src) -> const std::vector<LegLabel>& {
            check(!leg(src, roads.size()));
            return labels;
        }, inspect, [&](int v) { return stop(v); });
    }
    bool fast(PeriodPaths& result) {
        return result.uniform(scratch, int(roads.size()), 1, [&](int v, auto emit) {
            for (auto arc : roads[v])
                emit(arc.to, [&] { return ArcCost{arc.energy, arc.outage}; });
        }, [&](int v) { return stop(v); });
    }
};

void bounded_queue() {
    Fleet f(5, 7);
    f.roads[0] = {{1, 1}, {2, 6}, {3, 3}};
    f.roads[1] = {{2, 2}, {4, 5}};
    f.roads[2] = {{3, 1}};
    check(f.leg(0, 3));
    check(f.labels.size() == 3 && f.labels[2].parent == 1 && f.labels[2].remaining == 4);
    check(!f.leg(0, 5));
    check(f.labels[3].parent == 0 && f.labels[3].remaining == 4);
    // A cheaper detour to 2 found after its expansion is ignored.
    f.roads[1].clear();
    f.roads[3] = {{2, 1}};
    for (bool prune : {true, false}) {
        check(!f.leg(0, 5, prune) && f.labels[2].parent == 0 && f.labels[2].remaining == 1);
    }
    check(!f.leg(4, 1) && f.labels.size() == 1);
}

void small_delivery_networks() {
    // A later improvement to a closed junction can unlock depot 4 only
    // under the reopening policy. Road 2 -> 1 closes a free cycle.
    Fleet f(5, 7);
    f.roads[0] = {{1, 1}, {2, 6}, {3, 2}};
    f.roads[1] = {{2, 3}};
    f.roads[2] = {{1, 0}, {4, 4}};
    f.roads[3] = {{2, 0}};
    FixedReach<96, std::int16_t> stops;
    auto expand = [&](int v, int available, auto emit) {
        for (const auto& arc : f.roads[v])
            emit(arc.to, [&]() -> std::optional<int> {
                if (arc.energy > available) return {};
                return available - arc.energy;
            });
    };
    stops.run(5, 0, 7, Revisit::pending_only, expand);
    check(stops.remaining(2) == 3 && !stops.reached(4));
    stops.run(5, 0, 7, Revisit::reopen, expand);
    check(stops.remaining(2) == 5 && stops.remaining(4) == 1);
    stops.run(1, 0, 0, Revisit::pending_only, expand);
    check(stops.remaining(0) == 0 && !stops.remaining(1) && !stops.reached(-1) && !stops.reached(96));
    // Full queue, one free cycle, repeated discovery, and an invalid vertex.
    int visits = 0;
    stops.run(96, 0, 0, Revisit::reopen, [&](int, int, auto emit) {
        ++visits;
        for (int v = -1; v <= 96; ++v) emit(v, [] { return std::optional<int>(0); });
    });
    check(visits == 96 && stops.reached(95));
    bool rejected = false;
    try { stops.run(97, 0, 1, Revisit::reopen, expand); }
    catch (const std::invalid_argument&) { rejected = true; }
    check(rejected && !stops.reached(0));
    rejected = false;
    try {
        stops.run(2, 0, 1, Revisit::reopen, [](int, int, auto emit) {
            emit(1, [] { return std::optional<int>(2); });
        });
    } catch (const std::invalid_argument&) { rejected = true; }
    check(rejected);

    SplitMix64 rng{275};
    int checked = 0;
    for (int sample = 0; sample < 384; ++sample) {
        const int count = 1 + static_cast<int>(rng.next() % 96);
        const int charge = static_cast<int>(rng.next() % 32);
        f = Fleet(count, charge);
        for (auto& roads : f.roads)
            for (int j = 0; j < 6; ++j)
                roads.push_back({static_cast<int>(rng.next() % count), static_cast<int>(rng.next() % 7)});
        check(!f.leg(0, count));
        stops.run(count, 0, static_cast<std::int16_t>(charge), Revisit::pending_only, expand);
        std::array<int, 96> best;
        best.fill(-1);
        for (const auto& label : f.labels) best[label.vertex] = label.remaining;
        for (int v = 0; v < count; ++v) check(stops.remaining(v).value_or(-1) == best[v]);

        // Independent repeated relaxation, unrelated to either queue implementation.
        best.fill(-1);
        best[0] = charge;
        for (int step = 0; step < count; ++step) {
            auto previous = best;
            for (int v = 0; v < count; ++v)
                for (const auto& edge : f.roads[v])
                    best[edge.to] = std::max(best[edge.to], previous[v] - edge.energy);
            if (best == previous) break;
        }
        stops.run(count, 0, static_cast<std::int16_t>(charge), Revisit::reopen, expand);
        for (int v = 0; v < count; ++v) check(stops.remaining(v).value_or(-1) == best[v]);
        checked += count;
    }
    std::cout << checked << " local delivery endpoints checked under both policies\n";
}

void recharge() {
    Fleet f(6, 2);
    f.roads[0] = {{1, 1}, {2, 1}};
    f.roads[1] = {{3, 1}};
    f.roads[2] = {{3, 1}};
    f.roads[3] = {{4, 1}};
    f.roads[4] = {{5, 1}};
    f.allowance[3] = 0;
    PeriodPaths fast;
    fast.reset(0, 2, 3);
    check(f.fast(fast));
    check(!fast.pending() && fast.index(3) == -1 && fast.label(fast.index(5)).period == 3);
    check(fast.path(fast.index(5)) == std::vector<int>({0, 1, 3, 4, 5}));
    check(fast.best([](int v) { return v != 3; }) == fast.index(1));
    // A late irregular edge must discard every provisional stop before exact expansion.
    for (auto alt : {Road{5, 2}, Road{5, 1, true}, Road{5, 0}}) {
        f.roads[4][0] = alt;
        fast.reset(0, 2, 3);
        check(!f.fast(fast) && fast.stops().empty() && fast.index(4) < 0 && fast.expanded() == 0);
        check(fast.pending() && fast.path(fast.index(0)) == std::vector<int>{0});
        f.advance(fast);
        check(fast.expanded() == 1 && fast.index(4) < 0);
        f.advance(fast);
        check(fast.expanded() == 2 && fast.label(fast.index(4)).remaining == 0);
        check((fast.index(5) >= 0) == (alt.energy == 0));
        f.advance(fast);
        check(fast.index(5) >= 0 && !fast.pending());
    }
    // Vary the recharge amount per depot. The later source produces a
    // better endpoint with a different parent in the very same period.
    Fleet g(4, 2);
    g.roads[0] = {{1, 2}, {2, 2}};
    g.roads[1] = {{3, 1}};
    g.roads[2] = {{3, 1}};
    g.allowance[2] = 5;
    fast.reset(0, 2, 2);
    g.advance(fast);
    g.advance(fast);
    check(fast.stops().size() == 3 && fast.label(fast.index(3)).remaining == 4);
    check(fast.path(fast.index(3)) == std::vector<int>({0, 2, 3}));
}

void uniform_against_ordered() {
    SplitMix64 random{472};
    Fleet g(26, 4);
    PeriodPaths fast, exact;
    int compared = 0;
    for (int n = 0; n < 512; ++n) {
        const int size = 6 + int(random.next() % 21);
        g.roads.assign(size, {});
        const int energy = 1 + int(random.next() % 6);
        for (int i = 0; i < size; ++i) {
            g.allowance[i] = i && random.next() % 4 == 0 ? 0 : energy;
            for (int j = 0; j < size; ++j)
                if (j != i && random.next() % 5 == 0) g.roads[i].push_back({j, 1});
        }
        fast.reset(0, energy, 5);
        exact.reset(0, energy, 5);
        check(g.fast(fast));
        while (exact.pending()) g.advance(exact);
        check(fast.stops().size() == exact.stops().size());
        for (int v = 0; v < size; ++v) {
            ++compared;
            const int a = fast.index(v), b = exact.index(v);
            check((a < 0) == (b < 0));
            if (a >= 0) {
                const auto& x = fast.label(a);
                const auto& y = exact.label(b);
                check(x.period == y.period && x.remaining == y.remaining);
                const auto path = fast.path(a);
                check(path.front() == 0 && path.back() == v);
                for (std::size_t i = 1; i < path.size(); ++i)
                    check(std::ranges::any_of(g.roads[path[i-1]], [&](auto e) { return e.to == path[i]; }));
            }
        }
    }
    std::cout << compared << " uniform and exact delivery endpoints matched\n";
}
}

int main() {
    bounded_queue();
    small_delivery_networks();
    recharge();
    uniform_against_ordered();
}
