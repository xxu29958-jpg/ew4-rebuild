#include "rules/ai_plan.hpp"
#include "rules/commander_assignment.hpp"

#include <algorithm>

namespace ew4::rules {

std::optional<AiPlan> plan_ai_commander(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                     const BattleRulesContext& battle, int country) {
    for (const int id : position.countries.at(country).territory_order) {
        const auto& tile = position.tiles.at(id);
        if (!tile.construction || tile.construction->type == 255) continue;
        const auto found = std::find_if(battle.taverns.begin(), battle.taverns.end(),
            [id](const auto& tavern) { return tavern.tile == id; });
        if (found == battle.taverns.end() || ready_tavern_offers(*found, battle.round) == 0) continue;
        if (!tile.unit || tile.unit->commander) continue;
        const auto category = definitions.armies.at(tile.unit->definition_index).category;
        int minimum;
        if (tile.terrain_id == 1) {
            if (category != ArmyCategory::navy) continue;
            minimum = 126;
        } else {
            switch (category) {
                case ArmyCategory::infantry: minimum = 90; break;
                case ArmyCategory::cavalry: minimum = 100; break;
                case ArmyCategory::artillery: minimum = 60; break;
                default: continue;
            }
        }
        if (tile.unit->strength >= minimum) return AiPlan{-1, id, id, id, AiPlanKind::commander};
    }
    return {};
}

std::optional<AiPlan> plan_ai_action(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                   const BattleRulesContext& battle, int country, AiSearchBounds bounds,
                                   PlatformRandom& random) {
    if (!position.countries.contains(country) || country_is_defeated(position, country)) return {};
    if (auto plan = plan_ai_production(position, definitions, country, bounds, random)) return plan;
    if (auto plan = plan_ai_commander(position, definitions, battle, country)) return plan;
    return plan_ai_unit(position, definitions, country, bounds, random);
}
} // namespace ew4::rules
