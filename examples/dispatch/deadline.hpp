#pragma once

#include "connection.hpp"
#include "network.hpp"

#include <array>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace dispatch {

// Offline service quote. Either depot may dispatch once ready. At every
// station the consignment must arrive by closing, including at the origin.
// There is no permission to spend money or reserve a van in this query.
struct Deadline {
    static constexpr int horizon = (stops - 1) * road_limit;
    std::array<int, 2> ready{};
    std::array<int, stops> close{};

    bool available(const Network& g, int target) const {
        auto valid = [](int t) { return 0 <= t && t <= horizon; };
        for (int t : ready) if (!valid(t)) throw std::invalid_argument("invalid release");
        for (int t : close) if (!valid(t)) throw std::invalid_argument("invalid deadline");
        std::array<std::vector<std::pair<int, int>>, stops> reverse;
        for (int u = 0; u < stops; ++u)
            g.expand(u, [&](int v, int duration) { reverse[v].emplace_back(u, duration); });
        auto result = ew4::algorithms::has_connection<horizon, stops>(
            target, stops, [](int v) { return v; }, [&](int v) { return close[v]; },
            [&](int v) -> std::optional<int> {
                for (int i = 0; i < 2; ++i)
                    if (v == g.depot[i]) return ready[i];
                return {};
            },
            [&](int v, auto emit) {
                for (auto [u, duration] : reverse[v]) emit(u, duration);
                return true;
            });
        if (!result) throw std::invalid_argument("incomplete delivery query");
        return *result;
    }
};

} // namespace dispatch
