#pragma once
#include "runtime/game_state.hpp"

namespace ew4::runtime {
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
