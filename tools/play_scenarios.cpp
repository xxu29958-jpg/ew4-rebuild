#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "runtime/new_game.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace ew4;
using namespace rules;
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
void save_roundtrip(const runtime::GameState &state, const CombatDefinitions &definitions) {
    const auto bytes = persistence::encode_game_save(state, 1, definitions);
    const auto decoded = persistence::decode_game_save(bytes, state.content_id, definitions);
    require(decoded.state == state, "Scenario save changed modeled state");
}
void acknowledge(runtime::GameState &state, const CombatDefinitions &definitions) {
    int count = 0;
    while (state.turn.prompt != TurnPrompt::none) {
        require(++count < 100, "Dialogue did not finish");
        acknowledge_turn_prompt(state.position, definitions, state.battle, state.turn, state.battle_random);
    }
}
int next_player_round(runtime::GameState &state, const CombatDefinitions &definitions,
                      const std::filesystem::path &failure_path, int &rejections) {
    const int starting_round = state.battle.round;
    acknowledge(state, definitions);
    advance_battle_turn(state.position, definitions, state.battle, state.turn, state.battle_random);
    int ticks = 0;
    while (!state.battle.player_won && state.position.countries.at(state.turn.current_country).ai_controlled) {
        require(++ticks < 10000, "AI exceeded 10000 updates without returning to a player");
        acknowledge(state, definitions);
        if (state.ai.submitted) {
            const auto before = state;
            const auto result =
                settle_ai_command(state.position, definitions, state.battle, state.turn, state.headquarters,
                                  state.ai, state.battle_random, state.platform_random, AiPolicy::enhanced);
            if (const auto *card = std::get_if<CardPurchaseResult>(&result.action); card && !card->purchased) {
                // A native planner can submit an ineligible purchase. Refusal is
                // a completed command, not a successful purchase or a fatal turn.
                require(state.position == before.position && state.battle == before.battle &&
                            state.headquarters == before.headquarters &&
                            state.battle_random.state() == before.battle_random.state() &&
                            state.platform_random.state() == before.platform_random.state(),
                        "Rejected purchase changed authoritative game state");
                if (rejections++ == 0) {
                    std::cerr << failure_path.filename().string() << " rejected card " << result.command.card
                              << " at " << result.command.target << " for country " << result.command.country
                              << " in round " << state.battle.round << '\n';
                    const auto bytes = persistence::encode_game_save(before, 1, definitions);
                    std::ofstream failure(failure_path, std::ios::binary);
                    failure.write(reinterpret_cast<const char *>(bytes.data()),
                                  static_cast<std::streamsize>(bytes.size()));
                    require(static_cast<bool>(failure), "Could not retain rejected AI purchase state");
                }
            }
            if (const auto *commander = std::get_if<CommanderPurchaseResult>(&result.action))
                require(commander->purchased, "AI commander purchase failed");
        } else {
            (void)report_next_elimination(state.position, state.battle, false);
            advance_ai_tick(state.position, definitions, state.battle, state.turn, state.headquarters, state.ai,
                            state.bounds, state.battle_random, state.platform_random, false, AiPolicy::enhanced);
        }
    }
    require(state.battle.player_won || state.battle.round == starting_round + 1,
            "AI returned to a player without completing the opening round");
    save_roundtrip(state, definitions);
    return ticks;
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc != 4 && argc != 5)
            throw std::invalid_argument(
                "Usage: ew4-play-scenarios <staged-assets> <output.tsv> <launch|round|finish> [scenario.btl]");
        const std::filesystem::path assets(argv[1]);
        const std::string mode_arg(argv[3]);
        require(mode_arg == "launch" || mode_arg == "round" || mode_arg == "finish", "Unknown execution mode");
        std::ifstream catalog_input(assets / "combat-catalog.txt");
        const auto catalog = content::read_combat_catalog(catalog_input);
        std::ifstream content_input(assets / "content-id.txt");
        std::string content_id;
        std::getline(content_input, content_id);
        const auto europe = reference::read_world_map(tools::read_file(assets / "europe.bin"));
        const auto america = reference::read_world_map(tools::read_file(assets / "america.bin"));
        std::vector<std::filesystem::path> files;
        for (const auto &entry : std::filesystem::directory_iterator(assets))
            if ((argc != 5 || entry.path().filename() == argv[4]) && entry.path().extension() == ".btl" &&
                !entry.path().filename().string().starts_with("multiplay"))
                files.push_back(entry.path());
        std::sort(files.begin(), files.end());
        require(!files.empty(), "No scenarios found");
        require(!std::filesystem::exists(argv[2]), "Report already exists; preserve prior evidence");
        std::ofstream report(argv[2]);
        require(static_cast<bool>(report), "Cannot create report");
        report << "file\tstatus\tticks\tmilliseconds\tdetail\n";
        int passed = 0, failed = 0;
        for (const auto &file : files) {
            const auto started = std::chrono::steady_clock::now();
            const auto name = file.filename().string();
            try {
                const auto battle =
                    reference::read_battle_data(tools::read_file(file), reference::PayloadKind::scenario);
                require(battle.header.map_id() == 1 || battle.header.map_id() == 2, "Unsupported world map");
                const auto &world = battle.header.map_id() == 1 ? europe : america;
                const int mode = name.starts_with("conquest") ? 2 : name.starts_with("tutorial") ? 4 : 1;
                auto state = runtime::new_game(battle, world, catalog, content_id, mode, mode == 2 ? 0 : -1, 1729);
                save_roundtrip(state, catalog.definitions);
                const std::filesystem::path failure_path(std::string(argv[2]) + "." + name + ".failed.ew4save");
                int ticks = 0, rejections = 0;
                if (mode_arg == "round")
                    ticks = next_player_round(state, catalog.definitions, failure_path, rejections);
                if (mode_arg == "finish") {
                    while (!state.battle.player_won) {
                        require(state.battle.round <= 1000,
                                "Battle did not finish within the scenario round limit");
                        ticks += next_player_round(state, catalog.definitions, failure_path, rejections);
                    }
                    save_roundtrip(state, catalog.definitions);
                }
                const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now() - started)
                                    .count();
                report << name << "\tPASS\t" << ticks << '\t' << ms << "\tnew game, modeled state and " << mode_arg
                       << ", final round=" << state.battle.round << ", rejected purchases=" << rejections;
                if (state.battle.player_won)
                    report << ", player_won=" << *state.battle.player_won;
                report << '\n';
                ++passed;
            } catch (const std::exception &error) {
                report << name << "\tFAIL\t0\t0\t" << error.what() << '\n';
                std::cerr << name << ": " << error.what() << '\n';
                ++failed;
            }
            report.flush();
        }
        std::cout << "passed=" << passed << " failed=" << failed << '\n';
        return failed == 0 ? 0 : 1;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
