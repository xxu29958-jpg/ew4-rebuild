#pragma once

#include "rules/combat_inputs.hpp"

namespace ew4::rules {

struct TradeQuote {
    ResourceAmounts cost;
    ResourceAmounts received;
    bool affordable = false;
};

// Original scene gate: an owned market facility, outside multiplayer mode.
bool market_available(const CombatSnapshot& position, int country, int target, int game_mode);
// Offers 0..3 buy industry/food in small/large lots; 4..7 sell them.
// Commercial ability is max(nobility table, stored business ability), not
// the income multiplier. The price uses float32 and truncation.
TradeQuote quote_trade(const CombatSnapshot& position, int country, int target, int offer);
bool execute_trade(CombatSnapshot& position, int country, int target, int game_mode, int offer);

} // namespace ew4::rules
