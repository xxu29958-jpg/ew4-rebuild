#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "runtime/battle_messages.hpp"
#include "runtime/career_state.hpp"
#include <fstream>
#include <iostream>
#include <sstream>

using namespace ew4;
namespace fs = std::filesystem;
void require(bool value, const char *message) {
  if (!value)
    throw std::runtime_error(message);
}
std::string text(const fs::path &path) {
  std::ifstream input(path);
  require(bool(input), "Cannot open input");
  std::ostringstream output;
  output << input.rdbuf();
  return output.str();
}
int main(int argc, char **argv) {
  try {
    require(argc >= 4, "Expected mode assets before [actual action args]");
    const std::string mode = argv[1];
    const fs::path assets = argv[2];
    std::istringstream definitions(text(assets / "combat-catalog.txt"));
    const auto catalog = content::read_combat_catalog(definitions);
    const auto pack = text(assets / "content-id.txt"),
               profile = text(assets / "profile-content-id.txt");
    auto load = [&](const fs::path &path) {
      return persistence::decode_career_save(tools::read_file(path), pack,
                                             profile, catalog.definitions)
          .state;
    };
    auto expected = load(argv[3]);
    auto &game = *expected.battle;
    const auto &defs = catalog.definitions;
    if (mode == "failure-fixture") {
      require(argc == 5 && !fs::exists(argv[4]), "Fixture output must be new");
      require(!game.battle.player_won && !expected.campaign_result,
              "Failure fixture requires an unfinished campaign");
      // An explicit UI boundary fixture, never evidence of natural defeat.
      game.battle.round = game.battle.round_limit;
      game.battle.player_won = false;
      game.turn.prompt = rules::TurnPrompt::none;
      game.turn.dialogue.reset();
      std::istringstream campaigns(text(assets / "campaigns.txt"));
      runtime::settle_campaign_battle(expected, runtime::read_campaign_catalog(
          campaigns, text(assets / "campaign-content-id.txt")));
      require(expected.campaign_result && expected.campaign_result->awarded_medals == 0,
              "Defeat must not award victory medals");
      const auto bytes = persistence::encode_career_save(expected, 1, defs);
      std::ofstream output(argv[4], std::ios::binary);
      output.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
      require(bool(output), "Cannot write explicit failure fixture");
      std::cout << "Controlled round-limit defeat fixture; not a natural playthrough\n";
      return 0;
    }
    if (mode == "plan") {
      require(game.turn.prompt == rules::TurnPrompt::none && !game.battle.player_won,
              "Planner requires a playable position");
      // Advice consumes a copy's RNG and never writes the supplied save.
      for (int i = 4; i < argc; ++i) {
        auto &unit = game.position.tiles.at(std::stoi(argv[i])).unit;
        if (unit) { unit->movement = 0; unit->attack_blocked = true; }
      }
      const auto plan = rules::plan_ai_action(game.position, defs, game.battle, game.turn.current_country,
                                             game.bounds, game.platform_random);
      if (!plan) std::cout << "{\"kind\":\"end\"}\n";
      else {
        std::string kind;
        int target = plan->destination;
        switch (plan->kind) {
        case rules::AiPlanKind::card: kind = "card"; target = plan->intermediate; break;
        case rules::AiPlanKind::commander: kind = "commander"; target = plan->intermediate; break;
        case rules::AiPlanKind::attack: kind = "attack"; target = plan->intermediate; break;
        case rules::AiPlanKind::move_or_wait:
        case rules::AiPlanKind::move_attack:
        case rules::AiPlanKind::move_card:
          kind = plan->source == plan->intermediate ? "wait" : "move";
          target = plan->intermediate; break;
        }
        std::cout << "{\"kind\":\"" << kind << "\",\"source\":" << plan->source
                  << ",\"target\":" << target << ",\"card\":" << plan->card << "}\n";
      }
      return 0;
    }
    if (mode == "inspect") {
      const auto &country =
          game.position.countries.at(game.turn.current_country);
      const auto income =
          game.battle.round == 1
              ? country.resources
              : rules::country_income(game.position, defs,
                                      game.turn.current_country);
      std::cout << "{\"round\":" << game.battle.round
                << ",\"country\":" << game.turn.current_country
                << ",\"prompt\":" << static_cast<int>(game.turn.prompt)
                << ",\"dialogue\":" << game.turn.dialogue.value_or(-1)
                << ",\"ended\":"
                << (game.battle.player_won ? (*game.battle.player_won ? 1 : 0)
                                           : -1)
                << ",\"economy\":[" << income.money << ',' << income.industry
                << ',' << income.food << ','
                << (game.battle.round == 1
                        ? 0
                        : rules::country_food_consumption(
                              game.position, defs, game.turn.current_country))
                << "],\"units\":[";
      bool first = true;
      for (std::size_t i = 0; i < game.position.tiles.size(); ++i) {
        const auto &tile = game.position.tiles[i];
        if (!tile.unit)
          continue;
        if (!first)
          std::cout << ',';
        first = false;
        std::cout << '[' << i << ',' << tile.country.value_or(-1) << ','
                  << tile.unit->strength << ',' << tile.unit->movement << ','
                  << tile.unit->attack_blocked << ',' << tile.objective << ']';
      }
      std::cout << "]}" << '\n';
      return 0;
    }
    if (mode == "events") {
      game.turn = {game.turn.current_country, rules::TurnPrompt::none, {}};
      const auto original = game;
      rules::MovementResult move{rules::MovementStatus::applied};
      move.dialogue_requests = {1011, -1, 1024, 999999};
      runtime::present_action_dialogue(game, defs, move);
      auto reference = original;
      reference.turn.prompt = rules::TurnPrompt::dialogue;
      reference.turn.dialogue = 1024;
      require(game == reference,
              "Last valid capture dialogue must replace earlier content "
              "without any rule/RNG changes");
      rules::AttackResult attack{rules::AttackStatus::applied};
      rules::AttackDamageStep first{};
      first.result.dialogue_requests = {1011};
      rules::AttackDamageStep last{};
      last.result.dialogue_requests = {1024, 1013};
      attack.damage_steps = {first, last};
      runtime::present_action_dialogue(game, defs, attack);
      reference.turn.dialogue = 1013;
      require(game == reference,
              "Death dialogue order must follow settled damage order");
      game.battle.player_won = true;
      const auto saved = persistence::encode_game_save(game, 1, defs);
      require(persistence::decode_game_save(saved, pack, defs).state == game,
              "Terminal dialogue must survive save/load before result display");
      auto closed = game;
      rules::acknowledge_turn_prompt(closed.position, defs, closed.battle,
                                     closed.turn, closed.battle_random);
      reference = game;
      reference.turn.prompt = rules::TurnPrompt::none;
      reference.turn.dialogue.reset();
      require(
          closed == reference,
          "Closing terminal dialogue must not settle income/events/RNG again");
      std::cout
          << "Capture/death precedence, invalid ID rejection, whole-state "
             "neutrality, terminal save and acknowledgement passed\n";
      return 0;
    }
    require(mode == "compare" && argc >= 6, "Unknown comparison mode");
    const std::string action = argv[5];
    if (action == "ack")
      rules::acknowledge_turn_prompt(game.position, defs, game.battle,
                                     game.turn, game.battle_random);
    else if (action == "attack") {
      require(argc == 8, "Attack needs source and target");
      const auto result =
          rules::execute_attack(game.position, defs,
                                {game.turn.current_country, std::stoi(argv[6]),
                                 std::stoi(argv[7]), false},
                                game.battle, game.headquarters,
                                game.battle_random, game.platform_random);
      require(result.status == rules::AttackStatus::applied,
              "Expected attack rejected");
      runtime::present_action_dialogue(game, defs, result);
    } else if (action == "move") {
      require(argc == 8, "Move needs source and target");
      const auto result = rules::execute_movement(
          game.position, defs, game.turn.current_country, std::stoi(argv[6]),
          std::stoi(argv[7]), game.battle, game.battle_random, false,
          &game.headquarters);
      require(result.status == rules::MovementStatus::applied,
              "Expected move rejected");
      runtime::present_action_dialogue(game, defs, result);
    } else if (action == "end") {
      rules::advance_battle_turn(game.position, defs, game.battle, game.turn, game.battle_random);
      int ticks = 0;
      while (!game.battle.player_won && game.turn.prompt == rules::TurnPrompt::none &&
             game.position.countries.at(game.turn.current_country).ai_controlled) {
        require(++ticks <= 5000, "AI did not reach a prompt or player turn");
        if (game.ai.submitted) {
          const auto result = rules::settle_ai_command(game.position, defs, game.battle, game.turn,
              game.headquarters, game.ai, game.battle_random, game.platform_random);
          if (const auto *move = std::get_if<rules::MovementResult>(&result.action))
            runtime::present_action_dialogue(game, defs, *move);
          if (const auto *attack = std::get_if<rules::AttackResult>(&result.action))
            runtime::present_action_dialogue(game, defs, *attack);
        } else {
          (void)rules::report_next_elimination(game.position, game.battle, false);
          rules::advance_ai_tick(game.position, defs, game.battle, game.turn, game.headquarters,
              game.ai, game.bounds, game.battle_random, game.platform_random, false);
        }
      }
    } else if (action == "same") {
    } else
      throw std::invalid_argument("Unknown action");
    std::istringstream campaigns(text(assets / "campaigns.txt")),
        conquests(text(assets / "conquests.txt"));
    runtime::settle_campaign_battle(
        expected, runtime::read_campaign_catalog(
                      campaigns, text(assets / "campaign-content-id.txt")));
    runtime::settle_conquest_battle(
        expected, runtime::read_conquest_catalog(
                      conquests, text(assets / "conquest-content-id.txt")));
    require(expected == load(argv[4]),
            "Complete career differs from action replay");
    std::cout << "Complete career matches " << action
              << "; prompt, events, rewards, HQ, both RNG streams included\n";
  } catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
