#pragma once

#include <cstdint>

namespace ew4::rules {

// Authoritative mode registry for battle/world rule modules.
// Existing EW4 modes:
//   1 = Campaign
//   2 = Classic Conquest (conquest1..6)
//   3 = Skirmish / Multiplayer
//   4 = Tutorial (tutorials1..2)
//   5 = Global Conquest (v3 world + strategy/diplomacy closure)
enum class BattleMode : std::int32_t {
    campaign = 1,
    conquest = 2,
    skirmish = 3,
    tutorial = 4,
    global_conquest = 5,
};

struct ModeCapabilities {
    bool is_known = false;
    bool supports_offline_ai = false;
    bool supports_round_notices = false;
    bool supports_diplomacy_warnings = false;
    bool supports_commander_quotes = false;
    bool supports_market_trade = false;
    bool uses_global_strategy_layer = false;
    bool wrap_east_west = false;
    std::int32_t resource_balance_cap = 9999;
};

constexpr ModeCapabilities mode_capabilities(std::int32_t raw_mode) noexcept {
    switch (raw_mode) {
    case 1:
        return {true, true, true, true, true, true, false, false, 9999};
    case 2:
        return {true, true, true, true, true, true, false, false, 9999};
    case 3:
        return {true, false, false, false, false, false, false, false, 9999};
    case 4:
        return {true, true, false, false, false, true, false, false, 9999};
    case 5:
        return {true, true, false, false, true, true, true, true, 999999};
    default:
        return {};
    }
}

constexpr bool is_valid_battle_mode(std::int32_t raw_mode) noexcept {
    return mode_capabilities(raw_mode).is_known;
}

} // namespace ew4::rules
