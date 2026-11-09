#include "rules/hex_grid.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <stdexcept>

namespace ew4::rules {

std::int32_t HexGrid::tile_count() const {
    const auto count = std::int64_t{width} * height;
    if (width <= 0 || height <= 0 || count > std::numeric_limits<std::int32_t>::max()) {
        throw std::invalid_argument("Invalid hex grid dimensions");
    }
    return static_cast<std::int32_t>(count);
}

void HexGrid::require_tile(std::int32_t tile) const {
    if (tile < 0 || tile >= tile_count()) throw std::out_of_range("Tile outside hex grid");
}

std::array<std::int32_t, 6> HexGrid::neighbors(std::int32_t tile) const {
    require_tile(tile);
    const auto column = tile % width;
    const auto row = tile / width;
    const auto shift = row & 1;
    const std::array<std::array<std::int32_t, 2>, 6> offsets{{
        {1, 0}, {shift, 1}, {shift - 1, 1}, {-1, 0}, {shift - 1, -1}, {shift, -1}
    }};
    std::array<std::int32_t, 6> result{};
    for (std::size_t direction = 0; direction < offsets.size(); ++direction) {
        const auto x = column + offsets[direction][0];
        const auto y = row + offsets[direction][1];
        result[direction] = x < 0 || y < 0 || x >= width || y >= height ? -1 : y * width + x;
    }
    return result;
}

std::int32_t HexGrid::distance(std::int32_t from, std::int32_t to) const {
    require_tile(from);
    require_tile(to);
    const auto from_row = from / width;
    const auto to_row = to / width;
    const auto rows = std::abs(to_row - from_row);
    const auto columns = to % width - from % width;
    const auto left = -(rows + ((from_row + 1) & 1)) / 2;
    const auto right = (rows + (from_row & 1)) / 2;
    return rows + std::max({0, left - columns, columns - right});
}

} // namespace ew4::rules
