#pragma once

#include <algorithm>
#include <bit>
#include <cstdint>

namespace ew4::rules {
inline constexpr std::int32_t resource_cap = 9999;

// Original add-resource setters wrap a signed word, then clamp to 0..9999.
inline std::int32_t adjust_resource_balance(std::int32_t balance, std::int32_t delta) {
    const auto sum = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(balance) + static_cast<std::uint32_t>(delta));
    return std::clamp(sum, 0, resource_cap);
}
} // namespace ew4::rules
