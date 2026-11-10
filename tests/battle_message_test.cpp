#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "persistence/save_store.hpp"
#include "runtime/battle_messages.hpp"
#include "runtime/career_state.hpp"
#include "runtime/new_game.hpp"
#include <algorithm>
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
    if (mode == "legacy-history") {
      require(argc == 5 && fs::create_directories(argv[4]), "Migration output must be new");
      int count = 0;
      for (const auto &file : fs::recursive_directory_iterator(argv[3])) {
        if (!file.is_regular_file() || file.path().extension() != ".ew4save") continue;
        const auto original = tools::read_file(file.path());
        const auto prior = persistence::decode_game_save(original, pack, catalog.definitions);
        require(prior.format_version <= 2, "Expected a frozen older battle format");
        const auto folder = fs::path(argv[4]) / std::to_string(++count);
        fs::create_directory(folder);
        fs::copy_file(file.path(), folder / "slot-a.ew4save");
        require(persistence::save_game(folder, prior.state, catalog.definitions, prior.generation) == prior.generation + 1,
                "Older battle could not migrate");
        const auto restored = persistence::load_game(folder, pack, catalog.definitions);
        require(restored.saved && restored.saved->format_version == 3 && restored.saved->state == prior.state,
                "Migration changed historical battle state");
        const auto backup = folder / ("format-v" + std::to_string(prior.format_version) + "-generation-" +
                                      std::to_string(prior.generation) + ".ew4save");
        require(tools::read_file(backup) == original, "Migration did not preserve original bytes");
        std::cout << "Migrated copy, exact full state and old bytes retained: " << file.path().string() << '\n';
      }
      require(count > 0, "No historical saves tested");
      std::cout << count << " historical copies qualified; originals untouched\n";
      return 0;
    }
    auto expected = load(argv[3]);
    auto &game = *expected.battle;
    const auto &defs = catalog.definitions;
    if (mode == "elimination-fixture" || mode == "elimination-tests") {
      require(game.battle.game_mode == 2 && !game.battle.player_won && !game.ai.submitted,
              "Elimination fixture needs an idle unfinished conquest");
      game.turn = {game.turn.current_country};
      const int player = game.turn.current_country;
      require(!game.position.countries.at(player).ai_controlled, "Fixture needs a human turn");
      std::vector<int> victims;
      const int group = game.position.countries.at(player).relationship_group;
      for (const auto &[id, country] : game.position.countries)
        if (country.ai_controlled && country.relationship_group != group && country.relationship_group != 4 &&
            !country.territory_order.empty()) {
          victims.push_back(id);
          if (victims.size() == 2) break;
        }
      require(victims.size() == 2, "Fixture needs two enemy countries");
      for (int id : victims) {
        rules::transfer_defeated_country(game.position, id, player);
        game.position.countries.at(id).elimination_reported = false;
      }
      if (mode == "elimination-fixture") {
        require((argc == 5 || argc == 6) && !fs::exists(argv[4]), "Fixture output must be new");
        if (argc == 6) {
          require(std::string(argv[5]) == "ai", "Expected ai fixture kind");
          rules::advance_battle_turn(game.position, defs, game.battle, game.turn, game.battle_random);
          require(game.position.countries.at(game.turn.current_country).ai_controlled, "Expected AI turn");
        }
        const auto bytes = persistence::encode_career_save(expected, 1, defs);
        std::ofstream output(argv[4], std::ios::binary);
        output.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
        require(bool(output), "Cannot write controlled elimination fixture");
        std::cout << "Controlled UI fixture, not natural conquest: " << victims[0] << ' ' << victims[1] << '\n';
        return 0;
      }
      const auto before = game;
      require(runtime::pending_country_elimination(game) == victims[0] && game == before,
              "Pending query must be ordered and read-only");
      auto blocked = before;
      blocked.battle.player_won = true;
      const auto ended = blocked;
      require(!runtime::present_country_elimination(blocked) && blocked == ended,
              "Ended battle must bypass country notifications");
      blocked = before;
      blocked.turn.prompt = rules::TurnPrompt::round_notice;
      const auto waiting = blocked;
      require(!runtime::present_country_elimination(blocked) && blocked == waiting,
              "Existing prompt must not be replaced");
      blocked = before;
      blocked.ai.submitted = rules::AiCommand{};
      const auto submitted = blocked;
      require(!runtime::present_country_elimination(blocked) && blocked == submitted,
              "Unsettled action must precede elimination");
      // A due event detects accidental reuse of the round/dialogue close path.
      game.battle.events.push_back({99999, 2, 5, game.battle.round, 1011});
      for (auto &[id, country] : game.position.countries)
        if (country.ai_controlled && country.relationship_group == group)
          country.income_multiplier = .54f;
      for (int victim : victims) {
        auto reference = game;
        reference.position.countries.at(victim).elimination_reported = true;
        for (auto &[id, country] : reference.position.countries)
          if (country.ai_controlled && country.relationship_group == group)
            country.income_multiplier = .5f;
        reference.turn.prompt = rules::TurnPrompt::country_eliminated;
        reference.turn.eliminated_country = victim;
        require(runtime::present_country_elimination(game) && game == reference,
                "Elimination must report only one country, apply income floor, and not run AI/RNG");
        require(!runtime::present_country_elimination(game) && game == reference,
                "Pending elimination cannot apply income twice");
        const auto bytes = persistence::encode_career_save(expected, 9, defs);
        require(persistence::decode_career_save(bytes, pack, profile, defs).state == expected,
                "Elimination prompt and AI state must survive career save/load");
        const auto battle = persistence::encode_game_save(game, 9, defs);
        require(persistence::decode_game_save(battle, pack, defs).state == game,
                "Elimination prompt must survive standalone battle save/load");
        auto invalid = game;
        invalid.turn.eliminated_country = player;
        bool rejected = false;
        try { persistence::validate_game_state(invalid, defs); }
        catch (const persistence::SaveError &) { rejected = true; }
        require(rejected, "Invalid elimination prompt must be rejected");
        rules::acknowledge_turn_prompt(game.position, defs, game.battle, game.turn, game.battle_random);
        reference.turn.prompt = rules::TurnPrompt::none;
        reference.turn.eliminated_country.reset();
        require(game == reference && !game.battle.events.back().consumed,
                "Closing elimination must not resume round events or mutate RNG/AI/income");
      }
      require(!runtime::pending_country_elimination(game), "All queued countries must be reported once");
      std::cout << "Ordered elimination, gates, income floor, full-state acknowledgement, two save formats and invalid prompt passed\n";
      return 0;
    }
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
    if (action == "eliminate" || action == "entry-eliminate") {
      if (action == "entry-eliminate") runtime::select_battle_music(game);
      require(runtime::present_country_elimination(game), "Expected pending elimination");
    } else if (action == "entry") {
      runtime::select_battle_music(game);
    } else if (action == "ack-eliminate") {
      rules::acknowledge_turn_prompt(game.position, defs, game.battle, game.turn, game.battle_random);
      require(runtime::present_country_elimination(game), "Expected next pending elimination");
    } else if (action == "ack")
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
    } else if (action == "end" || action == "ack-ai") {
      if (action == "end")
        rules::advance_battle_turn(game.position, defs, game.battle, game.turn, game.battle_random);
      else
        rules::acknowledge_turn_prompt(game.position, defs, game.battle, game.turn, game.battle_random);
      int ticks = 0;
      while (!game.battle.player_won && game.turn.prompt == rules::TurnPrompt::none &&
             game.position.countries.at(game.turn.current_country).ai_controlled) {
        require(++ticks <= 5000, "AI did not reach a prompt or player turn");
        if (runtime::present_country_elimination(game)) break;
        if (game.ai.submitted) {
          const auto result = rules::settle_ai_command(game.position, defs, game.battle, game.turn,
              game.headquarters, game.ai, game.battle_random, game.platform_random);
          if (const auto *move = std::get_if<rules::MovementResult>(&result.action))
            runtime::present_action_dialogue(game, defs, *move);
          if (const auto *attack = std::get_if<rules::AttackResult>(&result.action))
            runtime::present_action_dialogue(game, defs, *attack);
        } else {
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
