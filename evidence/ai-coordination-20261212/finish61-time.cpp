// Link the shipping resolver and the previous ai_execution.cpp with its two
// exported entry points renamed. No observer or I/O inside the measured call.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_execution.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace ew4::rules {
extern decltype(advance_ai_tick) previous_tick;
}
using namespace ew4;
using namespace ew4::rules;
namespace fs = std::filesystem;

int main(int argc, char** argv) try {
    if (argc != 4) throw std::invalid_argument("assets handoff_list expected_directory");
    const auto file = [&](const char* name) {
        const auto bytes = tools::read_file(fs::path(argv[1]) / name);
        return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    };
    std::istringstream catalog(file("combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto id = file("content-id.txt");
    std::ifstream list(argv[2]);
    std::string sample, path;
    int step, count = 0;
    std::cout << "sample\torder\tbefore_us\tafter_us\n";
    while (list >> sample >> step) {
        if (!std::getline(list >> std::ws, path)) throw std::runtime_error("Missing archive path");
        const auto saved = persistence::decode_game_save(tools::read_file(path), id, defs);
        auto a = saved.state, b = saved.state;
        const auto measure = [&](runtime::GameState& w, decltype(advance_ai_tick)& run) {
            const auto begin = std::chrono::steady_clock::now();
            const auto t = run(w.position, defs, w.battle, w.turn, w.headquarters, w.ai, w.bounds, w.battle_random,
                               w.platform_random, false, AiPolicy::enhanced, &w.strategy_random, nullptr);
            const auto us = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now()-begin).count();
            if (t.status != AiTickStatus::country_advanced || !t.turn || t.plan || t.action)
                throw std::runtime_error("Unexpected handoff");
            return us;
        };
        const bool first = (count++ % 2 == 0);
        const auto x = first ? measure(a, previous_tick) : measure(b, advance_ai_tick);
        const auto y = first ? measure(b, advance_ai_tick) : measure(a, previous_tick);
        if (a != b || persistence::encode_game_save(b, 1, defs) !=
                       tools::read_file(fs::path(argv[3]) / (sample + ".ew4save")))
            throw std::runtime_error("Final state mismatch");
        std::cout << sample << '\t' << (first ? "AB" : "BA") << '\t' << (first ? x : y) << '\t'
                  << (first ? y : x) << '\n';
    }
    if (!list.eof() || !count) throw std::runtime_error("Invalid case list");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
