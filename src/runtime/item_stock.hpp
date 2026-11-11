#pragma once
#include <array>
#include <cstdint>

namespace ew4::runtime {
struct InventorySlot {
    std::int32_t item = -1, quantity = 0;
    bool operator==(const InventorySlot &) const = default;
};
struct BattleItemShop {
    std::int32_t tile = -1;
    std::array<InventorySlot, 14> offers{};
    bool operator==(const BattleItemShop &) const = default;
};
} // namespace ew4::runtime
