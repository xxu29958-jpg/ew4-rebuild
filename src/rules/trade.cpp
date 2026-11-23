#include "rules/trade.hpp"
#include "rules/resources.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace ew4::rules {

bool market_available(const CombatSnapshot& position, int country, int target, int game_mode) {
    if (game_mode == 3 || !position.countries.contains(country) || target < 0 ||
        static_cast<std::size_t>(target) >= position.tiles.size())
        return false;
    const auto& tile = position.tiles.at(target);
    return tile.active && commands_site(position, country, target) && tile.construction && tile.construction->facility == 1;
}

TradeQuote quote_trade(const CombatSnapshot& position, int country, int target, int offer) {
    if (offer < 0 || offer >= 8)
        throw std::invalid_argument("Trade offer outside original 0..7 range");
    const auto& tile = position.tiles.at(target);
    float multiplier = 3.0f;
    if (tile.unit && tile.unit->commander) {
        const auto& commander = *tile.unit->commander;
        constexpr std::array<int, 10> nobility_business{0, 1, 1, 1, 2, 2, 2, 3, 3, 4};
        const int business = std::max(nobility_business.at(commander.nobility_rank), commander.abilities[5]);
        // Preserve the original separately rounded multiply/add even on FMA targets.
        const volatile float surcharge = static_cast<float>(5 - business) * .4f;
        multiplier = surcharge + 1.0f;
    }
    constexpr std::array<int, 4> money{10, 50, 10, 50};
    constexpr std::array<int, 4> goods{2, 10, 50, 250};
    const int index = offer % 4;
    TradeQuote result;
    if (offer < 4) {
        result.cost.money = static_cast<int>(multiplier * static_cast<float>(money[index]));
        (index < 2 ? result.received.industry : result.received.food) = goods[index];
    } else {
        (index < 2 ? result.cost.industry : result.cost.food) =
            static_cast<int>(multiplier * static_cast<float>(goods[index]));
        result.received.money = money[index];
    }
    const auto balance = sector_funds(position,country,site_sector(position,target));
    result.affordable = balance.money >= result.cost.money && balance.industry >= result.cost.industry &&
                        balance.food >= result.cost.food;
    return result;
}

bool execute_trade(CombatSnapshot& position, int country, int target, int game_mode, int offer) {
    if (!market_available(position, country, target, game_mode))
        return false;
    const auto quote = quote_trade(position, country, target, offer);
    if (!quote.affordable)
        return false;
    auto& balance = position.countries.at(country).resources;
    const auto before = balance;
    // Only touched resources pass through the original clamping setters.
    if (offer < 4) {
        if (offer % 4 < 2)
            balance.industry = adjust_resource_balance(balance.industry, quote.received.industry);
        else
            balance.food = adjust_resource_balance(balance.food, quote.received.food);
        balance.money = adjust_resource_balance(balance.money, -quote.cost.money);
    } else {
        if (offer % 4 < 2)
            balance.industry = adjust_resource_balance(balance.industry, -quote.cost.industry);
        else
            balance.food = adjust_resource_balance(balance.food, -quote.cost.food);
        balance.money = adjust_resource_balance(balance.money, quote.received.money);
    }
    book_sector_transaction(position,country,site_sector(position,target),before);
    return true;
}

} // namespace ew4::rules
