#include "content/combat_catalog.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_front.hpp"
#include "rules/theater_belief.hpp"
#include "rules/theater_forward_model.hpp"
#include "rules/theater_ismcts.hpp"
#include "rules/theater_joint_internal.hpp"
#include "rules/theater_joint_tree.hpp"
#include "rules/theater_reachability.hpp"
#include "duel_record.hpp"
#include "file_bytes.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;
using namespace ew4::rules::theater_search;

namespace {

std::string read_text(const fs::path &p) {
    const auto b = tools::read_file(p);
    return std::string(reinterpret_cast<const char *>(b.data()), b.size());
}
} // namespace

#include "runtime/battle_messages.hpp"
#include "rules/decision_observer.hpp"
int main(int argc, char **argv) try {
    if (argc != 4)
        return 1;
    const fs::path assets = argv[1];
    std::istringstream catalog(read_text(assets / "combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto content = read_text(assets / "content-id.txt");
    const auto game = persistence::decode_game_save(tools::read_file(argv[2]), content, defs).state;
    const fs::path folder = argv[3];
    fs::create_directory(folder);
    auto sim = game;
    const int seat = game.turn.current_country;
    int n = 0;
    for (; n < 256 && sim.turn.current_country == seat && !sim.battle.player_won; n++) {
        if (sim.turn.prompt != TurnPrompt::none) {
            acknowledge_turn_prompt(sim.position, defs, sim.battle, sim.turn, sim.battle_random);
            continue;
        }
        JointDecisionTrace report;
        auto t = runtime::advance_computer_play(sim, defs, AiPolicy::enhanced, &report);
        if (n == 0) {
            if (!report.chosen())
                throw std::runtime_error("expected national review");
            std::cout << "TREE " << seat << " " << report.info_set_hash << " " << report.adjudication_mode
                      << " " << report.nodes_evaluated << " " << report.chosen_candidate_id << "\n";
            for (auto &c : report.candidates) {
                std::cout << "ROOT " << c.id << " " << c.label << " " << c.feasible << " " << c.root_visits
                          << " " << c.nodes_evaluated << " " << c.total_score << " " << c.infeasibility_reason
                          << "\n";
                if (!c.feasible || c.id == report.chosen_candidate_id)
                    for (auto &d : c.directives)
                        std::cout << "DIR " << c.id << " " << d.sector << " " << int(d.mission) << " "
                                  << d.target << " "
                                  << (d.target < 0 ? -1 : game.position.tiles[d.target].country.value_or(-1))
                                  << "\n";
            }
            auto encoded = persistence::encode_game_save(sim, 1, defs);
            std::ofstream stream(folder / "first.ew4save", std::ios::binary);
            stream.write(reinterpret_cast<const char *>(encoded.data()), encoded.size());
        }
        if (t.plan)
            std::cout << "PLAN " << n << " " << int(t.plan->kind) << " " << t.plan->source << " "
                      << t.plan->intermediate << " " << t.plan->destination << "\n";
        if (t.action)
            std::cout << "ACT " << n << " " << int(t.action->command.kind) << " " << t.action->command.source
                      << " " << t.action->command.target << "\n";
    }
    if (n == 256)
        throw std::runtime_error("no handover");
    auto encoded = persistence::encode_game_save(sim, 1, defs);
    std::ofstream stream(folder / "handover.ew4save", std::ios::binary);
    stream.write(reinterpret_cast<const char *>(encoded.data()), encoded.size());
    std::cout << "HANDOVER " << n << " " << sim.battle.round << " " << sim.turn.current_country << " "
              << sim.battle_random.state() << " " << sim.strategy_random.state() << "\n";
} catch (std::exception &e) {
    std::cerr << e.what() << '\n';
    return 3;
}
