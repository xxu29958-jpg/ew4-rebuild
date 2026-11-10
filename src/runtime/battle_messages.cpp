#include "runtime/battle_messages.hpp"

namespace ew4::runtime {
namespace {
void request(GameState &state, const rules::CombatDefinitions &definitions,
             int id) {
  const auto found = definitions.dialogues.find(id);
  if (found == definitions.dialogues.end() ||
      !definitions.commanders.contains(found->second.commander))
    return;
  state.turn.prompt = rules::TurnPrompt::dialogue;
  state.turn.dialogue = id;
}
} // namespace
void present_action_dialogue(GameState &state,
                             const rules::CombatDefinitions &definitions,
                             const rules::MovementResult &result) {
  for (int id : result.dialogue_requests)
    request(state, definitions, id);
}
void present_action_dialogue(GameState &state,
                             const rules::CombatDefinitions &definitions,
                             const rules::AttackResult &result) {
  for (const auto &step : result.damage_steps)
    for (int id : step.result.dialogue_requests)
      request(state, definitions, id);
}
} // namespace ew4::runtime
