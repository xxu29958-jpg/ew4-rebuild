#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <span>
#include <tuple>
#include <vector>

namespace ew4::algorithms {

struct WeightedSite {
    int vertex;
    int component; // Negative if there is no component constraint.
    int weight;
};

struct Partition {
    std::array<int, 2> centers{-1, -1};
    std::array<int, 2> components{-1, -1};
    bool split = false;

    bool separated() const noexcept { return components[0] >= 0 && components[1] >= 0; }

    template<class Distance>
    int nearest(int v, int component, Distance distance) const {
        if (!split) return 0;
        if (separated()) {
            if (component == components[0]) return 0;
            if (component == components[1]) return 1;
        }
        return distance(v, centers[0]) <= distance(v, centers[1]) ? 0 : 1;
    }
};

// At most two centers. Disconnected groups take precedence over diameter.
// Otherwise refine a farthest pair once, with weighted medoids and stable
// ties. The adapter decides whether both groups have enough work to keep.
template<class Distance>
Partition two_medoids(std::span<const WeightedSite> sites, int diameter, Distance distance) {
    Partition out;
    if (sites.size() < 2) return out;
    struct Group {
        std::int64_t total = 0;
        int weight = 0;
        int representative = -1;
    };
    std::map<int, Group> groups;
    for (const auto& site : sites) {
        if (site.component < 0) continue;
        auto& g = groups[site.component];
        g.total += site.weight;
        if (g.representative < 0 || site.weight > g.weight) {
            g.weight = site.weight;
            g.representative = site.vertex;
        }
    }
    if (groups.size() >= 2) {
        // Ascending component iteration keeps the smaller id on equal totals.
        std::array<std::int64_t, 2> best{};
        for (const auto& [id, group] : groups) {
            int k = group.total > best[0] || out.components[0] < 0 ? 0 : 1;
            if (out.components[k] >= 0 && group.total <= best[k]) continue;
            if (k == 0) {
                best[1] = best[0];
                out.components[1] = out.components[0];
                out.centers[1] = out.centers[0];
            }
            best[k] = group.total;
            out.components[k] = id;
            out.centers[k] = group.representative;
        }
        out.split = true;
        return out;
    }

    int maximum = -1;
    int a = -1, b = -1;
    for (std::size_t i = 0; i < sites.size(); ++i) {
        for (std::size_t j = i + 1; j < sites.size(); ++j) {
            const int x = sites[i].vertex, y = sites[j].vertex;
            const int d = distance(x, y);
            if (d > maximum || (d == maximum && std::tie(x, y) < std::tie(a, b))) {
                maximum = d;
                a = x;
                b = y;
            }
        }
    }
    if (maximum <= diameter || a < 0 || b < 0) return out;
    out.centers = {std::min(a, b), std::max(a, b)};
    out.split = true;
    std::array<std::vector<std::size_t>, 2> members;
    for (std::size_t i = 0; i < sites.size(); ++i)
        members[out.nearest(sites[i].vertex, -1, distance)].push_back(i);

    for (int k = 0; k < 2; ++k) {
        if (members[k].size() <= 1) continue;
        auto best = std::numeric_limits<std::int64_t>::max();
        for (auto i : members[k]) {
            std::int64_t cost = 0;
            const int v = sites[i].vertex;
            for (auto j : members[k])
                cost += static_cast<std::int64_t>(sites[j].weight) * distance(v, sites[j].vertex);
            if (cost < best || (cost == best && v < out.centers[k])) {
                best = cost;
                out.centers[k] = v;
            }
        }
    }
    out.split = distance(out.centers[0], out.centers[1]) > diameter;
    return out;
}

} // namespace ew4::algorithms
