#pragma once
#include "runtime/game_state.hpp"

namespace ew4::runtime {
// Original SceneTalk is reused: a later valid request replaces its content.
// The cursor is persisted with the action, including a terminal battle action.
void present_action_dialogue(GameState &state,
                             const rules::CombatDefinitions &definitions,
                             const rules::MovementResult &result);
void present_action_dialogue(GameState &state,
                             const rules::CombatDefinitions &definitions,
                             const rules::AttackResult &result);
} // namespace ew4::runtime
