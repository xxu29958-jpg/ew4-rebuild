#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>

namespace ew4::rules::movement_detail {

constexpr int terrain_plus_delay(int base, int delay) noexcept {
    return static_cast<int>(std::min<std::int64_t>(std::numeric_limits<int>::max(), std::int64_t{base} + delay));
}

// All callers supply the entry cost from their own observation and occupancy.
// An expensive first step can end the march with negative movement remaining.
struct MovementStep {
    int budget;
    int remaining;
    bool first;

    constexpr std::optional<std::int64_t> enter(int cost, int entry, int rivers, int bridges,
                                               bool changing_shore) const noexcept {
        if (cost < 0) return std::nullopt;
        if (changing_shore || ((rivers & ~bridges) & (1 << entry))) cost = budget;
        if (cost > remaining && (!first || remaining <= 0)) return std::nullopt;
        return std::int64_t{remaining} - cost;
    }
};

} // namespace ew4::rules::movement_detail
