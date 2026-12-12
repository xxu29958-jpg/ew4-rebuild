#pragma once

#include "rules/ai_production_plan.hpp"
#include "rules/battle_outcome.hpp"

namespace ew4::rules {

enum class AiPolicy { classic, enhanced, local }; // local preserves the pre-front enhanced planner for experiments.
inline bool uses_enhanced_ai(AiPolicy policy, int game_mode) {
    return policy != AiPolicy::classic && (game_mode == 1 || game_mode == 2);
}

inline bool candidate_theater_policy(const CombatSnapshot& board, const BattleRulesContext& battle, AiPolicy policy) {
    return policy == AiPolicy::enhanced && uses_enhanced_ai(policy, battle.game_mode) &&
           board.city_industry && !battle.command_centers.empty();
}

// A transport order follows the mover. Recruitment after stepping aside
// targets the original city and must retain its own permission checks.
inline bool is_transport_march(const AiPlan& plan) {
    return plan.kind == AiPlanKind::move_card && plan.card == 46 && plan.source != plan.intermediate &&
           plan.destination == plan.intermediate;
}

struct TheaterBeliefState;

std::optional<AiPlan> plan_ai_commander(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                     const BattleRulesContext& battle, int country);

// Production and the tavern precede unit decisions. The classic policy is also
// used by reference replays. Both policies use the same command executor.
std::optional<AiPlan> plan_ai_action(const CombatSnapshot& position, const CombatDefinitions& definitions,
                                   const BattleRulesContext& battle, int country, AiSearchBounds bounds,
                                   PlatformRandom& random, AiPolicy policy = AiPolicy::classic);

// Read-only view of the live thread-local large-map belief cache populated by `plan_ai_action`.
const TheaterBeliefState* last_ai_plan_cached_belief() noexcept;

} // namespace ew4::rules
