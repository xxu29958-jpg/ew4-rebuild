#pragma once
#include "rules/combat_inputs.hpp"

namespace ew4::rules {

int garrison_income(const CombatTileSnapshot& tile, const CombatUnitSnapshot& unit,
                    const CombatCountrySnapshot& country, const CombatDefinitions& definitions);
int objective_value(const CombatTileSnapshot& tile);
int threatened_objective(const CombatSnapshot& position, const CombatDefinitions& definitions, int tile);
// Named by tile so that a casualty or a move immediately changes the available relief.
struct CityGuard {
    int holder = -1;
    int relief = -1;
};
CityGuard assign_city_guard(const CombatSnapshot& position, const CombatDefinitions& definitions,
                            int country, int target);
bool reserve_ai_garrison(const CombatSnapshot& position, const CombatDefinitions& definitions, int tile);

} // namespace ew4::rules
