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
  state.turn.quote.reset();
  state.turn.eliminated_country.reset();
}
void request(GameState &state, const rules::CombatDefinitions &definitions,
             const rules::CommanderQuoteRequest &quote) {
  if (!definitions.commanders.contains(quote.commander))
    return;
  state.turn.prompt = rules::TurnPrompt::commander_quote;
  state.turn.quote = quote;
  state.turn.dialogue.reset();
  state.turn.eliminated_country.reset();
}
} // namespace
std::optional<std::int32_t> pending_country_elimination(const GameState &state) {
  if (state.battle.player_won || state.turn.prompt != rules::TurnPrompt::none ||
      state.ai.submitted)
    return {};
  for (const auto &[id, country] : state.position.countries)
    if (country.relationship_group != 4 && !country.elimination_reported &&
        country.territory_order.empty())
      return id;
  return {};
}
bool present_country_elimination(GameState &state) {
  if (!pending_country_elimination(state))
    return false;
  state.turn.eliminated_country =
      rules::report_next_elimination(state.position, state.battle, false);
  state.turn.prompt = rules::TurnPrompt::country_eliminated;
  return true;
}

void present_action_dialogue(GameState &state,
                             const rules::CombatDefinitions &definitions,
                             const rules::MovementResult &result) {
  for (int id : result.dialogue_requests)
    request(state, definitions, id);
  for (const auto &quote : result.quotes)
    request(state, definitions, quote);
}
void present_action_dialogue(GameState &state,
                             const rules::CombatDefinitions &definitions,
                             const rules::AttackResult &result) {
  for (const auto &step : result.damage_steps) {
    for (int id : step.result.dialogue_requests)
      request(state, definitions, id);
    for (const auto &quote : step.result.quotes)
      request(state, definitions, quote);
  }
}
} // namespace ew4::runtime
