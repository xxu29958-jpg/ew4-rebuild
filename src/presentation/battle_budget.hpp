#pragma once

#include "rules/country_turn.hpp"
#include <utility>

namespace ew4::presentation {
struct BattleBudget {
    int owner;
    bool sector;
    rules::ResourceAmounts funds;

    // The notice reports national income and consumption, not the balance.
    std::pair<rules::ResourceAmounts, int> economy(const rules::CombatSnapshot& board,
                                                  const rules::CombatDefinitions& defs, int round) const {
        const auto& nation = board.countries.at(owner);
        const auto income = round == 1 ? nation.resources : rules::country_income(board, defs, owner);
        const int consumed = nation.last_food_paid ? *nation.last_food_paid :
            (round == 1 ? 0 : rules::country_food_consumption(board, defs, owner));
        return {income, consumed};
    }
};

inline BattleBudget battle_budget(const rules::CombatSnapshot& board, int actor, int player) {
    // The acting country changes as orders settle. The human keeps command
    // of the same sector, including when delegating other sectors at home.
    if (board.city_industry && board.player_sector >= 0 && player >= 0)
        return {player, true, rules::sector_funds(board, player, board.player_sector)};
    const auto& current = board.countries.at(actor);
    if (board.city_industry && !current.ai_controlled)
        return {actor, false, rules::sector_funds(board, actor, board.player_sector)};
    return {actor, false, current.resources};
}
} // namespace ew4::presentation
