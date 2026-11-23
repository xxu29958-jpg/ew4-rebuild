#pragma once
#include "runtime/game_state.hpp"

namespace ew4::runtime {
// Submit or settle one computer decision through the same queued path for
// Android and headless play. The caller handles elimination prompts first.
rules::AiTickResult advance_computer_play(GameState& game, const rules::CombatDefinitions& definitions,
                                         rules::AiPolicy policy, rules::JointDecisionTrace* decision = nullptr);
int advance_computer_batch(GameState& game,const rules::CombatDefinitions& defs,rules::AiPolicy policy,int limit);
std::string commander_quote_text_key(const rules::CommanderQuoteRequest& quote);
// Normal battle updates report one eliminated country before the next AI
// action, including idle human turns. The caller saves before publishing.
std::optional<std::int32_t> pending_country_elimination(const GameState &state);
bool present_country_elimination(GameState &state);

// Original SceneTalk is reused: a later valid request replaces its content.
// The cursor is persisted with the action, including a terminal battle action.
void present_action_dialogue(GameState &state,
                             const rules::CombatDefinitions &definitions,
                             const rules::MovementResult &result);
void present_action_dialogue(GameState &state,
                             const rules::CombatDefinitions &definitions,
                             const rules::AttackResult &result);
} // namespace ew4::runtime
