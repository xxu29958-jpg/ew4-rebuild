#pragma once

#include "rules.hpp"

#include <array>
#include <bit>
#include <string_view>
#include <vector>

namespace dispatch {

inline constexpr std::string_view schema = "relay.1.departure";
inline constexpr std::array<std::string_view, 6> features{
    "slack", "minutes", "load", "jam_permille", "route_stops", "entropy_milli"};
using Inputs = std::array<float, features.size()>;

inline Inputs inputs(const Network& g, const Market& b, const Belief& belief, int from, Job job) {
    const Path& p = g.path(from, job.to);
    int risk = 0;
    for (int i = 0; i < stops; ++i) if (p.trace & (1U << i)) risk += belief.weight[i];
    return {float(job.due - b.day - shifts(p.distance)), float(p.distance), float(job.load),
            float(risk), float(std::popcount(p.trace)), float(belief.entropy)};
}

inline Inputs inputs(const Network& g, const View& v, int van, Job job) {
    const auto& b = v.market;
    return inputs(g, b, v.belief, b.firms[b.actor()].vans[van].at, job);
}

// Generate feasible combinations using only current public terms and
// the same validator called at submission. Waiting is always represented.
inline std::vector<Manifest> offers(const Network& g, const Market& b) {
    if (b.finished()) return {};
    std::vector<Manifest> result;
    Manifest current = idle;
    auto walk = [&](auto& self, int k) -> void {
        if (k == fleet) {
            result.push_back(current);
            return;
        }
        self(self, k + 1);
        for (const auto& j : b.jobs) {
            current[k] = j.id;
            if (quote(g, b, current).status == Status::accepted) self(self, k + 1);
        }
        current[k] = -1;
    };
    walk(walk, 0);
    return result;
}

} // namespace dispatch
