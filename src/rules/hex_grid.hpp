#pragma once

#include <array>
#include <cstdint>

namespace ew4::rules {

// Original row-major map, odd rows shifted right. -1 denotes an absent neighbor.
// Global maps enable wrap_east_west for continuous cylindrical East-West adjacency.
struct HexGrid {
    bool operator==(const HexGrid&) const = default;
    std::int32_t width;
    std::int32_t height;
    bool wrap_east_west = false;
    std::int32_t tile_count() const;
    void require_tile(std::int32_t tile) const;
    std::array<std::int32_t, 6> neighbors(std::int32_t tile) const;
    std::int32_t distance(std::int32_t from, std::int32_t to) const;
    // Shortest signed column delta from `from` to `to`, respecting wrap_east_west.
    std::int32_t wrapped_column_delta(std::int32_t from, std::int32_t to) const;
};

} // namespace ew4::rules
