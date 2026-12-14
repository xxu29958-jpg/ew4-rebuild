#include "features.hpp"
#include "journal.hpp"

#include "graph.hpp"
#include "itinerary.hpp"

#include <algorithm>
#include <iostream>
#include <numeric>
#include <optional>
#include <sstream>
#include <stdexcept>

namespace dispatch {
namespace {
void check(bool ok, const char* message) {
    if (!ok) throw std::logic_error(message);
}

template<class F>
void reject(F test) {
    try { test(); }
    catch (const std::runtime_error&) { return; }
    throw std::logic_error("accepted corrupted input");
}

void routes(const Network& g) {
    math::BoundedDistances from;
    math::FixedReach<stops> reach;
    for (int u = 0; u < stops; ++u) {
        // Reuse the local movement frontier against independently computed
        // reverse distances, including exact deadlines and zero budget.
        for (int deadline = 0; deadline <= (stops - 1) * road_limit; ++deadline) {
            reach.run(stops, u, deadline, math::Revisit::reopen, [&](int v, int left, auto emit) {
                g.expand(v, [&](int w, int minutes) {
                    emit(w, [&]() -> std::optional<int> {
                        if (minutes > left) return {};
                        return left - minutes;
                    });
                });
            });
            for (int v = 0; v < stops; ++v) {
                const int balance = deadline - g.minutes(u, v);
                check(reach.remaining(v) == (balance >= 0 ? std::optional<int>{balance} : std::nullopt),
                      "deadline frontier mismatch");
            }
        }
        auto dist = from.calculate(stops, u, stops * road_limit, stops,
            [&](int v, auto emit) { g.expand(v, emit); });
        check(dist.size() == stops, "disconnected");
        for (auto [v, expected] : dist) {
            check(g.minutes(u, v) == expected, "reverse distance");
            auto curve = g.route(u, v);
            check(!curve.empty() && curve.size() <= 8 * (stops - 1) + 1, "curve size");
            check(curve.front().x == g.xy[u].x && curve.front().y == g.xy[u].y &&
                  curve.back().x == g.xy[v].x && curve.back().y == g.xy[v].y, "curve endpoints");
            unsigned mask = 1u << u;
            for (int i = u; i != v; ) {
                i = g.path(i, v).parent;
                check(i >= 0 && i < stops && !(mask & (1u << i)), "route loop");
                mask |= 1u << i;
            }
            check(mask == g.path(u, v).trace, "route exposure");
        }
    }
}

void rules(const Network& g) {
    auto s = start(g, 987, 0);
    auto& b = s.market;
    for (int i = 0; i < batch; ++i) b.jobs[i] = {i, g.depot[0], 1 + i % 3, 4, 28};
    auto refuse = [&](Status expected, Manifest jobs, int side = 0, int offset = 0, Key tweak = 0) {
        const auto id = fingerprint(g, s);
        const auto c = Command{view(g, s).key ^ tweak, b.turn + offset, side, jobs};
        std::vector<Receipt> traces;
        check(submit(g, s, c, &traces) == expected, "wrong refusal");
        check(fingerprint(g, s) == id && traces.empty(), "refusal consumed state");
    };
    refuse(Status::authority, idle, 1);
    refuse(Status::stale, idle, 0, 1);
    refuse(Status::stale, idle, 0, 0, 1);
    refuse(Status::unknown, {-2, -1, -1});
    refuse(Status::unknown, {batch, -1, -1});
    refuse(Status::duplicate, {0, 0, -1});
    refuse(Status::heavy, {2, -1, -1});
    refuse(Status::capacity, {0, 1, 2});
    b.jobs[0].due = 0;
    refuse(Status::deadline, {0, -1, -1});
    b.jobs[0].due = 4;
    b.firms[0].cash = 6;
    refuse(Status::cash, {0, 1, -1});
    b.firms[0].cash = initial_cash;
    b.firms[0].vans[0].start = 0;
    refuse(Status::unavailable, {0, -1, -1});
    b.firms[0].vans[0].start = -1;
    for (auto& v : b.firms[1].vans) v.at = g.depot[0];
    std::vector<Receipt> receipts;
    auto take = [&](Manifest order) {
        auto v = view(g, s);
        check(submit(g, s, {v.key, b.turn, b.actor(), order}, &receipts) == Status::accepted,
              "legal purchase refused");
        check(audit(b).empty(), "transaction audit");
    };
    take({0, -1, -1});
    check(receipts.empty() && b.firms[0].vans[0].arrival == 0 &&
          b.firms[0].revenue == 0 && b.firms[0].paid == 3, "commitment paid as delivery");
    take({0, -1, -1});
    while (!b.finished()) take(idle);
    check(receipts.size() == 2 && b.firms[0].served + b.firms[1].served == 1 &&
          b.firms[0].beaten + b.firms[1].beaten == 1, "competition");
    check(b.firms[0].revenue + b.firms[1].revenue == 28, "double payment");
    refuse(Status::over, idle);
}

void traffic(const Network& g) {
    Market sample{};
    for (auto& van : sample.firms[0].vans) van.at = g.depot[0];
    const int depot = g.depot[0];
    const Survey visible = survey(g, sample, depot, 0);
    check(visible.sighted == depot && visible.contains(depot), "missing exact position");
    Belief fixed;
    fixed.weight[depot] = 1000;
    const auto exact = trace_traffic(g, visible, 0, &fixed);
    check(exact.current[depot] == 1. && !exact.recovered && exact.previous[depot] == 1., "bad exact mass");
    int missed = 0;
    for (int i = 0; i < stops; ++i) {
        if (visible.contains(i)) continue;
        ++missed;
        const auto seen = survey(g, sample, i, 0);
        check(seen.inspected == visible.inspected && seen.sighted < 0, "unseen traffic in report");
        const auto x = trace_traffic(g, seen, 1, &fixed);
        check(x.recovered && x.current[depot] == 0. && x.current[i] > 0. &&
              std::accumulate(x.previous.begin(), x.previous.end(), 0.) == 0., "fabricated origin");
        for (int j = 0; j < stops; ++j)
            if (!seen.contains(j)) {
                check(survey(g, sample, j, 0) == seen, "hidden value changed sensor mask");
                check(observe(g, sample, fixed, i, 0) == observe(g, sample, fixed, j, 0), "hidden read");
            }
    }
    check(missed > 0 || visible.inspected == (1u << stops) - 1, "missing traffic");
    try {
        trace_traffic(g, {(1u << stops) - 1, -1}, 0, nullptr);
        check(false, "accepted impossible observation");
    } catch (const std::logic_error& e) {
        check(std::string_view(e.what()) == "no stop agrees with this survey", "wrong rejection");
    }
}

void history(const Network& g, const Network& other) {
    constexpr Key cfg = 134;
    auto m = begin(g, 99001, 1);
    while (!m.world.market.finished()) {
        auto& w = m.world;
        const auto v = view(g, w);
        auto hidden = w;
        hidden.jam = (w.jam + 1) % stops;
        hidden.traffic.next();
        hidden.demand.next();
        hidden.beliefs[1 - v.market.actor()] = {};
        check(view(g, hidden).key == v.key && fingerprint(g, hidden) != fingerprint(g, w), "information leak");
        check(std::accumulate(v.belief.weight.begin(), v.belief.weight.end(), 0) == 1000, "belief mass");
        for (Key k = 0; k < 16; ++k) {
            auto test = sample(g, v, k, k == 0);
            check(view(g, test).key == v.key && v.belief.weight[test.jam] > 0, "unsupported sample");
        }
        const auto pool = offers(g, v.market);
        check(!pool.empty(), "missing wait");
        for (auto loads : pool)
            check(quote(g, v.market, loads).status == Status::accepted, "invalid generated plan");
        const Command order{v.key, w.market.turn, w.market.actor(), pool.back()};
        check(apply(g, m, order) == Status::accepted, "commit");
        const auto bytes = save(g, m, cfg);
        auto rebuilt = restore(g, bytes, cfg);
        check(rebuilt.log == m.log && rebuilt.delivered == m.delivered, "event drift");
        check(fingerprint(g, rebuilt.world) == fingerprint(g, w) && save(g, rebuilt, cfg) == bytes, "save drift");
        reject([&] { restore(g, bytes, cfg + 1); });
        reject([&] { restore(other, bytes, cfg); });
        reject([&] { restore(g, bytes.substr(0, bytes.size() - 1), cfg); });
        reject([&] { restore(g, bytes + "x", cfg); });
        rebuilt.log.back().traffic ^= 1;
        reject([&] { restore(g, save(g, rebuilt, cfg), cfg); });
        rebuilt.log = m.log;
        rebuilt.log.back().command.side ^= 1;
        reject([&] { restore(g, save(g, rebuilt, cfg), cfg); });
        if (m.log.size() > 1) {
            rebuilt.log = m.log;
            std::swap(rebuilt.log[0], rebuilt.log[1]);
            reject([&] { restore(g, save(g, rebuilt, cfg), cfg); });
        }
    }
}
} // namespace
} // namespace dispatch

int main(int argc, char** argv) try {
    using namespace dispatch;
    const bool traffic_only = argc == 3 && std::string_view(argv[2]) == "--traffic-only";
    if (traffic_only) {
        const auto networks = read_networks(argv[1]);
        for (const auto& g : networks) traffic(g);
        std::cout << "survey checks " << networks.size() << '\n';
        return 0;
    }
    const bool routes_only = argc == 3 && std::string_view(argv[2]) == "--routes-only";
    if (argc != 2 && !routes_only) return 2;
    auto all = read_networks(argv[1]);
    check(all.size() >= 2, "need distinct networks");
    reject([] { parse_networks("network canal 0 0 10"); });
    reject([] { parse_networks("network canal 0 1 10 16 20"); });
    for (std::size_t i = 0; i < all.size(); ++i) {
        routes(all[i]);
        if (routes_only) continue;
        traffic(all[i]);
        rules(all[i]);
        history(all[i], all[(i + 1) % all.size()]);
    }
    std::cout << "networks " << all.size() << " routes " << stops * stops * all.size()
              << " deadline checks " << (1 + (stops - 1) * road_limit) * stops * stops * all.size()
              << " resumptions " << (routes_only ? 0 : 2 * days * all.size()) << '\n';
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
