#pragma once

#include "rules/territory.hpp"
#include "rules/unit_turn.hpp"

namespace ew4::rules {

float commander_income_multiplier(const CombatUnitSnapshot& unit, const CombatDefinitions& definitions);
ResourceAmounts tile_income(const CombatTileSnapshot& tile, const CombatDefinitions& definitions,
                            bool dynamic_battlefield = false);
ResourceAmounts country_income(const CombatSnapshot& position, const CombatDefinitions& definitions, std::int32_t country);
std::int32_t country_food_consumption(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                      std::int32_t country);

void allocate_theater_income(CombatSnapshot& board, const CombatDefinitions& definitions, int country,
                             ResourceAmounts credited, bool opening);

struct CountryTurnStart {
    ResourceAmounts income{};
    std::int32_t food_consumed = 0;
    std::vector<TerritoryChange> territory_changes{};
    std::vector<std::pair<std::int32_t,UnitTurnRefresh>> refreshed_units{};
};

// Original country endpoints. The outer round scheduler owns which country
// runs next and when these may be called. These do not execute AI or events.
// Start visits appended territory too, matching the native linked-list walk.
CountryTurnStart begin_country_turn(CombatSnapshot& position, const CombatDefinitions& definitions,
                                    std::int32_t country, std::int32_t round);
void finish_country_turn(CombatSnapshot& position, const CombatDefinitions& definitions,
                         std::int32_t country, BattleRandom& random);

} // namespace ew4::rules
