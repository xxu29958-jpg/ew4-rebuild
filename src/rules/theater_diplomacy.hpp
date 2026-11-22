#pragma once

#include "rules/battle_outcome.hpp"
#include "rules/combat_inputs.hpp"
#include "rules/strategy_random.hpp"

#include <string>

namespace ew4::rules {

struct AiExecutionState;

// Populates initial 1805 diplomatic matrix and persistent opening doctrines via StrategyRandom.
void initialize_theater_diplomacy(CombatSnapshot& board, const CombatDefinitions& defs,
                                  const BattleRulesContext& battle, StrategyRandom& rng);

// Atomically updates diplomacy between `a` and `b`, clearing invalidated orders/directives/pending AI commands.
bool apply_diplomatic_change(CombatSnapshot& board, const CombatDefinitions& defs, AiExecutionState* ai, int a, int b,
                             DiplomaticStatus new_status, int round, std::string reason, int expires_round = 0);

// Debits real donor treasury & credits real recipient treasury/sector_budgets for allied/military-access support.
bool grant_diplomatic_aid(CombatSnapshot& board, int donor, int recipient, ResourceAmounts amount, int round,
                          int duration_rounds, std::string reason);

// Evaluates ongoing aid commitments, expiring treaties, credible coalition aid, and threat responses per country turn.
void evaluate_theater_diplomacy(CombatSnapshot& board, const CombatDefinitions& defs, const BattleRulesContext& battle,
                                int country, StrategyRandom* rng, AiExecutionState* ai = nullptr);

[[nodiscard]] const char* diplomatic_status_name(DiplomaticStatus status);
[[nodiscard]] const char* opening_doctrine_name(OpeningDoctrine doctrine);

} // namespace ew4::rules
