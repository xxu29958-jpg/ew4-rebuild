#pragma once

#include "rules/ai_production_plan.hpp"
#include "rules/battle_outcome.hpp"

namespace ew4::rules {

enum class AiPolicy { classic, enhanced, local }; // local preserves the pre-front enhanced planner for experiments.
inline bool uses_enhanced_ai(AiPolicy policy, int game_mode) {
    return policy != AiPolicy::classic && (game_mode == 1 || game_mode == 2);
}

std::optional<AiPlan> plan_ai_commander(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                     const BattleRulesContext& battle, int country);

// Production and the tavern precede unit decisions. The classic policy is also
// used by reference replays. Both policies use the same command executor.
std::optional<AiPlan> plan_ai_action(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                   const BattleRulesContext& battle, int country, AiSearchBounds bounds,
                                   PlatformRandom& random, AiPolicy policy = AiPolicy::classic);

} // namespace ew4::rules
