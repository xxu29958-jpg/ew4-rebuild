#pragma once

#include "rules/ai_production_plan.hpp"
#include "rules/battle_outcome.hpp"

namespace ew4::rules {

std::optional<AiPlan> plan_ai_commander(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                     const BattleRulesContext& battle, int country);

// Full original decision sequence: defeat check, weighted production, tavern,
// then the first eligible unit. No command is submitted by this query.
std::optional<AiPlan> plan_ai_action(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                   const BattleRulesContext& battle, int country, AiSearchBounds bounds,
                                   PlatformRandom& random);

} // namespace ew4::rules
