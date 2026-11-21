#include "rules/ai_garrison.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/battle_outcome.hpp"
#include "rules/country_turn.hpp"
#include "rules/movement.hpp"
#include <algorithm>

namespace ew4::rules {

// Only the extra income attributable to this garrison belongs to its placement decision.
int garrison_income(const CombatTileSnapshot& tile, const CombatUnitSnapshot& unit,
                    const CombatCountrySnapshot& country, const CombatDefinitions& definitions) {
    if (!tile.construction || !unit.commander) return 0;
    auto empty = tile;
    empty.unit.reset();
    const auto base = tile_income(empty, definitions);
    empty.unit = unit;
    const auto staffed = tile_income(empty, definitions);
    const int money = staffed.money - base.money;
    const int industry = staffed.industry - base.industry;
    const int food = staffed.food - base.food;
    return static_cast<int>((money + industry) * country.income_multiplier) +
           food * (country.morale_pressure > 0 ? 2 : 1);
}

int objective_value(const CombatTileSnapshot& tile) {
    if (battle_objective_markers(tile).area) return 190;
    if (tile.construction && tile.construction->capital_id >= 0) return 125;
    return 0;
}

int threatened_objective(const CombatSnapshot& position, const CombatDefinitions& definitions, int tile) {
    const auto& stronghold = position.tiles.at(tile);
    const int value = objective_value(stronghold);
    if (value == 0 || !stronghold.country) return 0;
    const int group = group_of(position, stronghold);
    const auto neighbors = position.grid.neighbors(tile);
    for (int edge = 0; edge < 6; ++edge) {
        if (neighbors[edge] < 0) continue;
        const auto& neighbor = position.tiles[neighbors[edge]];
        if (!neighbor.unit || !hostile(group, group_of(position, neighbor))) continue;
        const auto& unit = *neighbor.unit;
        const auto type = definitions.armies.at(unit.definition_index).category;
        if (type == ArmyCategory::fort) continue;
        // Test entry after our garrison leaves. A ship offshore cannot occupy an inland objective.
        if (movement_entry_cost(position, definitions, tile, edge, type, unit.transported, false,
                                {*neighbor.country, false, -1}) >= 0) return value;
    }
    return 0;
}

CityGuard assign_city_guard(const CombatSnapshot& position, const CombatDefinitions& definitions,
                            int country, int target) {
    const auto& city = position.tiles.at(target);
    CityGuard guard;
    if (city.country != country || !city.construction || city.terrain_id == 1) return guard;
    if (city.unit) guard.holder = target;
    int best = 0;
    for (int tile : position.countries.at(country).territory_order) {
        const auto& site = position.tiles[tile];
        if (tile == target || !site.unit || site.terrain_id == 1) continue;
        const auto& unit = *site.unit;
        const auto category = definitions.armies.at(unit.definition_index).category;
        const int distance = position.grid.distance(tile,target);
        if (distance > 12 || category == ArmyCategory::fort || category == ArmyCategory::navy ||
            std::int64_t{unit.strength} * 2 < unit.maximum_strength || reserve_ai_garrison(position,definitions,tile)) continue;
        // A depleted or immobile occupying unit can still receive relief. Prefer a healthy,
        // nearby field unit. Its task persists even after it spends its movement this turn.
        const int priority = 100 - 6*distance + static_cast<int>(std::int64_t{20}*unit.strength/std::max(1,unit.maximum_strength));
        if (priority > best) { best = priority; guard.relief = tile; }
    }
    return guard;
}

bool reserve_ai_garrison(const CombatSnapshot& position, const CombatDefinitions& definitions, int tile) {
    const auto& unit = position.tiles.at(tile).unit;
    if (!unit) return false;
    if (unit->behavior == 3 || threatened_objective(position, definitions, tile) > 0) return true;
    const auto& origin = position.tiles.at(tile);
    return origin.country && unit->commander && commander_income_multiplier(*unit, definitions) > 1 &&
           garrison_income(origin, *unit, position.countries.at(*origin.country), definitions) > 0;
}

} // namespace ew4::rules
