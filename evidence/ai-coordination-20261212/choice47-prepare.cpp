// Normalize the new round notice and pass the first player seat on an in-memory
// copy of the existing checkpoint. Do not issue unit orders or start a game.
#include "content/combat_catalog.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/battle_turn.hpp"
#include "rules/ai_execution.hpp"
#include "rules/country_turn.hpp"
#include "runtime/battle_messages.hpp"
#include "file_bytes.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;

namespace {
void ensure(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}
std::string read_text(const fs::path& path) {
    const auto bytes = tools::read_file(path);
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}
void prepare(const CombatDefinitions& defs, const std::string& id, const fs::path& file, const fs::path& output) {
    const auto bytes = tools::read_file(file);
    const auto original = persistence::decode_game_save(bytes, id, defs);
    auto g = original.state;
    const int round = g.battle.round;
    ensure(original.format_version == 29 && !g.battle.player_won && !g.ai.submitted &&
           g.turn.prompt == TurnPrompt::round_notice && candidate_theater_policy(g.position,g.battle,AiPolicy::enhanced),
           "unexpected source");
    int player = -1, prompts = 0;
    for (int step = 0; step < 32; ++step) {
        ensure(!g.battle.player_won && g.battle.round == round, "unexpected boundary");
        if (g.turn.prompt != TurnPrompt::none) {
            acknowledge_turn_prompt(g.position, defs, g.battle, g.turn, g.battle_random);
            ++prompts;
            continue;
        }
        if (runtime::present_country_elimination(g)) continue;
        const int seat = g.turn.current_country;
        if (!computer_turn(g.position, seat)) {
            ensure(player == -1, "a second player turn");
            player = seat;
            advance_battle_turn(g.position, defs, g.battle, g.turn, g.battle_random, &g.strategy_random);
            continue;
        }
        ensure(!g.ai.followup && !g.ai.submitted && !fs::exists(output), "unexpected command or destination");
        const auto data = persistence::encode_game_save(g, original.generation, defs, original.viewport);
        ensure(persistence::decode_game_save(data, id, defs).state == g, "round trip changed state");
        std::ofstream f(output, std::ios::binary);
        f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        f.close();
        ensure(bool(f), "write failure");
        std::cout << round << '\t' << player << '\t' << prompts << '\t' << seat << '\t'
                  << g.position.delegated_turn << '\n';
        return;
    }
    throw std::runtime_error("no handover");
}
}
int main(int argc, char** argv) try {
    ensure(argc > 2 && (argc - 2) % 2 == 0, "assets and pairs of source and output");
    const fs::path assets = argv[1];
    std::istringstream catalog(read_text(assets / "combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto id = read_text(assets / "content-id.txt");
    std::cout << "round\tpassed_player\tprompts\tstart_seat\tdelegated\n";
    for (int i = 2; i < argc; i += 2) prepare(defs, id, argv[i], argv[i+1]);
} catch (const std::exception& ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
