// Uninstrumented production entry. The caller verifies V29 and asset hashes.
// stdin: public case key, expected information hash, path (may contain spaces).
#define NOMINMAX
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_allegiance.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/theater_joint_tree.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#pragma comment(lib,"psapi.lib")
#else
#include <sys/resource.h>
#endif

using namespace ew4;
using namespace ew4::rules;
namespace fs = std::filesystem;

static std::string text(const fs::path& name) {
    const auto bytes = tools::read_file(name);
    return {reinterpret_cast<const char*>(bytes.data()),bytes.size()};
}
static std::uint64_t peak() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS info{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(),&info,sizeof(info))) throw std::logic_error("memory");
    return info.PeakWorkingSetSize;
#else
    struct rusage info{};
    if (getrusage(RUSAGE_SELF, &info)) throw std::logic_error("memory");
    return static_cast<std::uint64_t>(info.ru_maxrss)*1024;
#endif
}
static std::uint64_t cycles() {
#ifdef _WIN32
    ULONG64 n{};
    if (!QueryThreadCycleTime(GetCurrentThread(),&n)) throw std::logic_error("thread");
    return n;
#else
    return 0;
#endif
}
int main(int argc, char** argv) try {
    static_assert(CandidateDecision::built);
    using Clock = std::chrono::steady_clock;
    if (argc != 2) return 2;
    const fs::path folder(argv[1]);
    std::istringstream cat(text(folder/"combat-catalog.txt"));
    const auto d = content::read_combat_catalog(cat).definitions;
    const auto cid = text(folder/"content-id.txt");
    std::string key, path;
    std::uint64_t info{};
    while (std::cin >> key >> info >> std::ws && std::getline(std::cin,path)) {
        const auto g = persistence::decode_game_save(tools::read_file(path),cid,d).state;
        const int seat = g.turn.current_country;
        if (g.ai.submitted || g.battle.player_won || g.turn.prompt != TurnPrompt::none ||
            !computer_turn(g.position,seat)) throw std::logic_error("inactive");
        CandidateDecision enabled(seat,true);
        const auto old_ticks = cycles();
        const auto start = Clock::now();
        const auto t = evaluate_theater_joint_tree(g.position,d,g.battle,seat);
        const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start);
        const auto ticks = cycles()-old_ticks;
        if (t.info_set_hash != info || t.nodes_evaluated > 96 || !t.chosen()) throw std::logic_error("identity");
        std::cout << key << '\t' << elapsed.count() << '\t' << ticks << '\t' << peak() << '\t'
                  << t.info_set_hash << '\t' << t.nodes_evaluated << '\t' << t.adjudication_panel_draws
                  << '\t' << t.chosen_candidate_id;
        for (const auto& c : t.candidates) if (c.feasible)
            std::cout << '\t' << c.id << ',' << c.nodes_evaluated << ',' << c.root_visits << ','
                      << c.search_horizon << ',' << c.total_score;
        std::cout << '\n';
    }
    return std::cin.eof() && std::cout ? 0 : 2;
} catch (const std::exception& err) {
    std::cerr << err.what() << '\n';
    return 1;
}
