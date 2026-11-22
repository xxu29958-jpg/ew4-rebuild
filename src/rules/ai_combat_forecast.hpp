#pragma once
#include "rules/ai_tactics.hpp"

namespace ew4::rules {

std::optional<SteadyAttack> preferred_ai_attack(const DamageExchangeInput& exchange);
// Percent of matched forecasts in which the garrison survives one shot per listed enemy.
int garrison_survival_percent(const CombatSnapshot& position, const CombatDefinitions& definitions,
                              int city, const std::vector<int>& enemies);
int ready_support_damage(const CombatSnapshot& position, const CombatDefinitions& definitions,
                         int country, int lead, int target);
int exchange_value(const CombatSnapshot& position, const CombatDefinitions& definitions,
                   int from, int target, int own_group, int supporting_damage);
std::optional<AiPlan> better_opening_shot(const CombatSnapshot& current, const CombatSnapshot& firing_board,
                                        const CombatDefinitions& definitions, int country, int lead,
                                        int landing, int target);

} // namespace ew4::rules
