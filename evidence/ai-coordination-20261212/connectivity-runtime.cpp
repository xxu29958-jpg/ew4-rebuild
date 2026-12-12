#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/theater_joint_tree.hpp"
#include "runtime/battle_messages.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>

namespace fs = std::filesystem;
using namespace ew4;
using namespace ew4::rules;

namespace {

std::string read_text(const fs::path &p) {
    const auto b = tools::read_file(p);
    return std::string(reinterpret_cast<const char *>(b.data()), b.size());
}
} // namespace

int main(int argc, char **argv) try {
    if (argc < 4)
        return 1;
    const fs::path assets = argv[1], out = argv[2];
    if (!fs::create_directory(out))
        throw std::runtime_error("use a new output directory");
    std::istringstream catalog(read_text(assets / "combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto content = read_text(assets / "content-id.txt");
    for (int i = 3; i < argc; ++i) {
        const fs::path file = argv[i];
        const auto game = persistence::decode_game_save(tools::read_file(file), content, defs).state;
        const int seat = game.turn.current_country;
        std::vector<long long> times;
        std::vector<std::byte> saved;
        int chosen = -1, nodes = -1;
        for (int run = 0; run < 12; ++run) {
            auto sim = game;
            JointDecisionTrace trace;
            const auto start = std::chrono::steady_clock::now();
            const auto tick = runtime::advance_computer_play(sim, defs, AiPolicy::enhanced, &trace);
            const auto elapsed = std::chrono::steady_clock::now() - start;
            if (!trace.chosen() || trace.nodes_evaluated > 96)
                throw std::runtime_error("expected review");
            const auto bytes = persistence::encode_game_save(sim, 1, defs);
            if (run == 0) {
                saved = bytes;
                if (fs::exists(out / file.filename()))
                    throw std::runtime_error("duplicate checkpoint name");
                std::ofstream stream(out / file.filename(), std::ios::binary);
                stream.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
                stream.close();
                if (!stream)
                    throw std::runtime_error("cannot store first decision");
                chosen = trace.chosen_candidate_id;
                nodes = trace.nodes_evaluated;
                std::cout << file.stem().string() << '\t' << seat << '\t' << game.battle.round << '\t'
                          << game.position.tiles.size() << '\t' << trace.info_set_hash << '\t' << chosen
                          << '\t' << nodes << '\t' << game.battle.taverns.size() << '\n';
                if (tick.plan)
                    std::cout << "plan\t" << int(tick.plan->kind) << '\t' << tick.plan->source << '\t'
                              << tick.plan->intermediate << '\t' << tick.plan->destination << '\n';
                for (const auto &root : trace.candidates)
                    std::cout << "root\t" << root.id << '\t' << root.feasible << '\t' << root.root_visits
                              << '\t' << root.nodes_evaluated << '\t' << root.total_score << '\n';
            } else {
                if (trace.chosen_candidate_id != chosen || trace.nodes_evaluated != nodes || saved != bytes)
                    throw std::runtime_error("unstable");
                times.push_back(std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count());
            }
        }
        std::sort(times.begin(), times.end());
        PROCESS_MEMORY_COUNTERS counters{};
        if (!GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof counters))
            return 2;
        std::cout << "perf\t" << times.front() << '\t' << times[5] << '\t' << times.back() << '\t'
                  << counters.PeakWorkingSetSize << '\n';
    }
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 3;
}
