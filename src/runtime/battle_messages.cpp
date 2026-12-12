#include "runtime/battle_messages.hpp"
#include <stdexcept>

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
std::string commander_quote_text_key(const rules::CommanderQuoteRequest& quote) {
  const char* prefix = nullptr;
  switch (quote.kind) {
  case rules::CommanderQuoteKind::death: prefix = "desc_retreat "; break;
  case rules::CommanderQuoteKind::kill: prefix = "desc_destroy enemy "; break;
  case rules::CommanderQuoteKind::capture: prefix = "desc_occupy "; break;
  case rules::CommanderQuoteKind::alliance_protest: prefix = "desc_alliance protest "; break;
  case rules::CommanderQuoteKind::alliance_neutral: prefix = "desc_alliance neutral "; break;
  case rules::CommanderQuoteKind::neutral_protest: prefix = "desc_neutral protest "; break;
  case rules::CommanderQuoteKind::declare_war: prefix = "desc_neutral declarewar "; break;
  }
  if (!prefix || quote.variant < 1 || quote.variant > rules::quote_variant_count(quote.kind))
    throw std::invalid_argument("Invalid commander quote text request");
  return prefix + std::to_string(quote.variant);
}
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
  if (result.diplomacy_quote) request(state, definitions, *result.diplomacy_quote);
}
rules::AiTickResult advance_computer_play(GameState& game, const rules::CombatDefinitions& definitions,
                                         rules::AiPolicy policy, rules::JointDecisionTrace* decision) {
    if (!game.ai.submitted)
        return rules::advance_ai_tick(game.position, definitions, game.battle, game.turn, game.headquarters,
                                      game.ai, game.bounds, game.battle_random, game.platform_random, false, policy,
                                      &game.strategy_random, decision);
    rules::AiTickResult tick;
    tick.status = rules::AiTickStatus::executed;
    tick.action = rules::settle_ai_command(game.position, definitions, game.battle, game.turn,
                                           game.headquarters, game.ai, game.battle_random, game.platform_random, policy);
    if (auto move = std::get_if<rules::MovementResult>(&tick.action->action))
        present_action_dialogue(game, definitions, *move);
    if (auto attack = std::get_if<rules::AttackResult>(&tick.action->action))
        present_action_dialogue(game, definitions, *attack);
    return tick;
}
int advance_computer_batch(GameState& game,const rules::CombatDefinitions& defs,rules::AiPolicy policy,int limit) {
    int steps=0;
    while (steps<limit && !game.battle.player_won && game.turn.prompt==rules::TurnPrompt::none) {
        if (present_country_elimination(game)) break;
        if (!rules::computer_turn(game.position, game.turn.current_country)) break;
        advance_computer_play(game,defs,policy);
        ++steps;
    }
    return steps;
}
} // namespace ew4::runtime
