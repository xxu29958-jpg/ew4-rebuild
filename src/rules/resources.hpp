#pragma once

#include <algorithm>
#include <bit>
#include <cstdint>

namespace ew4::rules {
// Original add-resource setters wrap a signed word, then clamp to 0..9999.
inline std::int32_t adjust_resource_balance(std::int32_t balance, std::int32_t delta) {
    const auto sum = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(balance) + static_cast<std::uint32_t>(delta));
    return std::clamp(sum, 0, 9999);
}
} // namespace ew4::rules
