#pragma once

#include <array>
#include <cstdint>

namespace ew4::rules {

// Original row-major map, odd rows shifted right. -1 denotes an absent neighbor.
struct HexGrid {
    bool operator==(const HexGrid&) const = default;
    std::int32_t width;
    std::int32_t height;
    std::int32_t tile_count() const;
    void require_tile(std::int32_t tile) const;
    std::array<std::int32_t, 6> neighbors(std::int32_t tile) const;
    std::int32_t distance(std::int32_t from, std::int32_t to) const;
};

} // namespace ew4::rules
