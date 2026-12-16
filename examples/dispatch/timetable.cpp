// Read-only route and quotation table. The alternative overnight rule is
// local to this executable. Neither the game nor its planner calls this file.
#include "rules.hpp"
#include "deadline.hpp"
#include "itinerary.hpp"

#include <algorithm>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <vector>

namespace dispatch {
namespace {
void require(bool value) {
    if (!value) throw std::logic_error("inconsistent route");
}

// One arc per minute. The original network has asymmetric road lengths.
// Private intermediate markers cannot turn onto another road.
struct Clock {
    static constexpr int span = 4;
    std::vector<std::vector<int>> next;
    math::PeriodPaths::Workspace scratch;
    math::OrderedLeg visit;
    std::vector<math::LegLabel> local;

    explicit Clock(const Network& g) : next(stops) {
        for (int source = 0; source < stops; ++source) {
            for (auto [v, minutes] : g.roads[source]) {
                int u = source;
                for (int i = 1; i < minutes; ++i) {
                    const int marker = int(next.size());
                    next[u].push_back(marker);
                    next.emplace_back();
                    u = marker;
                }
                next[u].push_back(v);
            }
        }
    }

    std::array<int, stops> shifts_from(int start, bool stations_only) {
        const int n = int(next.size());
        const auto stop = [=](int i) { return !stations_only || i < stops; };
        const int horizon = (stops - 1) * road_limit;
        math::PeriodPaths fast, exact;
        fast.reset(start, span, horizon);
        exact.reset(start, span, horizon);
        require(fast.uniform(scratch, n, 1, [&](int u, auto emit) {
            for (int v : next[u]) emit(v, [] { return math::ArcCost{1}; });
        }, stop));
        auto inspect = [](math::LegLabel a) { return a; };
        while (exact.pending()) {
            exact.advance([&](int u) -> const std::vector<math::LegLabel>& {
                const bool cut = visit.run(n, u, span, next.size(), true, local, inspect,
                    [](math::LegLabel a, int) { return a; },
                    [&](math::LegLabel x, bool, auto emit) {
                        if (x.remaining > 0)
                            for (int v : next[x.vertex])
                                emit(v, [&] { return std::optional{x.remaining - 1}; });
                    });
                require(!cut);
                return local;
            }, inspect, stop);
        }
        std::array<int, stops> result{};
        for (int to = 0; to < stops; ++to) {
            const int a = fast.index(to), b = exact.index(to);
            require((a < 0) == (b < 0));
            result[to] = -1;
            if (a < 0) continue;
            require(fast.label(a).period == exact.label(b).period &&
                    fast.label(a).remaining == exact.label(b).remaining);
            // Include the one-shift minimum even if the two stations coincide.
            result[to] = std::max(1, fast.label(a).period);
            if (!stations_only)
                require(fast.path(a).size() == exact.path(b).size());
        }
        return result;
    }
};

void table(const Network& g) {
    Clock clock(g);
    math::FixedReach<stops> frontier;
    constexpr int limit = (stops - 1) * road_limit;
    for (int from = 0; from < stops; ++from) {
        frontier.run(stops, from, limit, math::Revisit::reopen, [&](int u, int left, auto emit) {
            g.expand(u, [&](int v, int minutes) {
                emit(v, [&]() -> std::optional<int> {
                    if (minutes > left) return {};
                    return left - minutes;
                });
            });
        });
        const auto regular = clock.shifts_from(from, false);
        const auto restricted = clock.shifts_from(from, true);
        for (int to = 0; to < stops; ++to) {
            const int time = g.minutes(from, to);
            require(frontier.remaining(to) == limit - time && shifts(time) == regular[to]);
            require(restricted[to] < 0 || restricted[to] >= regular[to]);
            std::cout << g.name << '\t' << g.identity << '\t' << from << '\t' << to << '\t'
                      << time << '\t' << regular[to] << '\t' << restricted[to];
            for (int load = 1; load <= 3; ++load)
                std::cout << '\t' << price(g, from, Job{0, to, load, 0, 0});
            std::cout << '\n';
        }
    }
}
} // namespace
} // namespace dispatch

int main(int argc, char** argv) try {
    if (argc == 3 && std::string_view(argv[2]) == "--deadlines") {
        const auto networks = dispatch::read_networks(argv[1]);
        std::string name;
        while (std::cin >> name) {
            const auto found = std::find_if(networks.begin(), networks.end(),
                [&](const auto& g) { return name == g.name; });
            if (found == networks.end()) throw std::invalid_argument("unknown network");
            int to{};
            dispatch::Deadline query;
            std::cin >> to >> query.ready[0] >> query.ready[1];
            for (auto& value : query.close) std::cin >> value;
            if (!std::cin) throw std::invalid_argument("incomplete deadlines");
            const bool available = query.available(*found, to);
            std::cout << name << '\t' << to << '\t' << available << '\n';
        }
        if (!std::cin.eof() || !std::cout) throw std::runtime_error("deadline I/O");
        return 0;
    }
    if (argc != 2) throw std::invalid_argument("usage: relay_timetable networks.txt [--deadlines]");
    std::cout << "network\tmap_key\tfrom\tto\tminutes\tshifts\tstations_only\tbill1\tbill2\tbill3\n";
    for (const auto& g : dispatch::read_networks(argv[1])) dispatch::table(g);
    if (!std::cout) throw std::runtime_error("table write");
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
