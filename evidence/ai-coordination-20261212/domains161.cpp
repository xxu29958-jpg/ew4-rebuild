// Two external consumers of the same static distance API. No new decisions.
#include "distance_snapshot.hpp"
#include "rules/hex_grid.hpp"
#include "rules.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace {
using Study = ew4::algorithms::DistanceSnapshot<std::uint64_t>;
using Edges = std::vector<Study::Edge>;

void check(bool condition) {
    if (!condition) throw std::logic_error("distance reconciliation failed");
}

// Only for the checked, flat, non-wrapping fixture. One visible occupancy
// may remove a vertex. The revealed map necessarily contains the whole disk.
void flat() {
    const ew4::rules::HexGrid grid{17,11,false};
    Edges edges;
    for (int v = 0; v < grid.tile_count(); ++v)
        for (int u : grid.neighbors(v)) if (u >= 0) edges.push_back({v,u,2});
    int first = 0, seen = 0;
    std::map<int, Study> bases;
    while (std::cin >> first >> seen) {
        const Study::Context context{1,first,8};
        auto& base = bases.try_emplace(first, context, grid.tile_count(), edges).first->second;
        std::vector<int> blocked;
        if (seen >= 0) blocked.push_back(seen);
        auto result = base.revise(context, blocked);
        check(result.has_value());
        for (int t : result->distance) std::cout << (t >= 0);
        std::cout << ' ' << result->invalidated << ' ' << result->settled << '\n';
    }
    check(std::cin.eof() && !bases.empty());
}

Edges roads(const dispatch::Network& g) {
    Edges edges;
    for (int v = 0; v < dispatch::stops; ++v)
        g.expand(v,[&](int u, int t) { edges.push_back({v,u,t}); });
    return edges;
}

// Reparse a legal change through the original consumer, including its
// precomputed authoritative least-cost paths. Keep edge identity explicit.
dispatch::Network replace(const dispatch::Network& g, const Study::Edge& edge, int ticks) {
    std::ostringstream raw;
    auto old = roads(g);
    raw << "network " << g.name << ' ' << g.depot[0] << ' ' << g.depot[1] << ' ' << old.size()/2;
    for (const auto& p : g.xy) raw << ' ' << int(p.x) << ' ' << int(p.y);
    auto cost = [&](int a, int b) {
        for (auto r : g.roads[a])
            if (r.to == b) return a == edge.from && b == edge.to ? ticks : r.minutes;
        throw std::logic_error("missing road");
    };
    for (const auto& e : old) if (e.from < e.to)
        raw << ' ' << e.from << ' ' << e.to << ' ' << cost(e.from,e.to) << ' ' << cost(e.to,e.from);
    return dispatch::parse_networks(raw.str()).at(0);
}

void relay(const char* path) {
    constexpr int n = dispatch::stops;
    const auto networks = dispatch::read_networks(path);
    int changes = 0, changed = 0, endpoints = 0, receipts = 0, quotes = 0, misses = 0;
    struct Ride { int from, day, paid; dispatch::Job job; };
    std::vector<Ride> accepted;
    Ride row{};
    while (std::cin >> row.from >> row.day >> row.paid >> row.job.id >> row.job.to
           >> row.job.load >> row.job.due >> row.job.fare) accepted.push_back(row);
    check(std::cin.eof());
    for (const auto& g : networks) {
        const auto edges = roads(g);
        auto context = [&](int u) { return Study::Context{g.identity,u,(n-1)*dispatch::road_limit}; };
        std::vector<Study> bases;
        for (int u = 0; u < n; ++u) {
            bases.emplace_back(context(u), n, edges);
            for (int v = 0; v < n; ++v)
                check(g.minutes(u,v) == bases.back().base().distance[v]);
        }
        if (g.name == "canal") for (const auto& r : accepted) {
            ++receipts;
            check(dispatch::price(g,r.from,r.job) == r.paid);
            check(r.day + dispatch::shifts(bases[r.from].base().distance[r.job.to]) <= r.job.due);
        }
        for (std::size_t j = 0; j < edges.size(); ++j) {
            for (int ticks = 1; ticks <= dispatch::road_limit; ++ticks) {
                if (edges[j].cost == ticks) continue;
                const std::array<Study::Change,1> patch{{{j,ticks}}};
                const auto updated = replace(g,edges[j],ticks);
                ++changes;
                std::array<std::vector<int>,n> duration;
                for (int u = 0; u < n; ++u) {
                    auto result = bases[u].revise(context(u),{},patch);
                    check(result.has_value());
                    duration[u] = std::move(result->distance);
                    for (int v = 0; v < n; ++v) {
                        ++endpoints;
                        check(duration[u][v] == updated.minutes(u,v));
                        changed += g.minutes(u,v) != duration[u][v];
                    }
                }
                if (g.name == "canal") for (const auto& r : accepted) {
                    const auto& job = r.job;
                    const int d = duration[r.from][job.to];
                    const int delta = d - g.minutes(r.from,job.to);
                    check(dispatch::price(updated,r.from,job) - r.paid == delta);
                    quotes += delta != 0;
                    misses += r.day + dispatch::shifts(d) > job.due;
                }
            }
        }
    }
    std::cout << networks.size() << ' ' << changes << ' ' << endpoints << ' ' << changed
              << ' ' << receipts << ' ' << quotes << ' ' << misses << '\n';
}
}

int main(int argc, char** argv) try {
    if (argc == 1) flat();
    else if (argc == 2) relay(argv[1]);
    else return 2;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
