// Dump legal commitments by content, preserving tied-priority front binding.
// For an unscored observation compile against a scratch copy of the generator
// returning trace just before its final resolve(std::move(trace), canonical_count).
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/theater_joint_tree.hpp"
#include <algorithm>
#include <bit>
#include <filesystem>
#include <iostream>
#include <numeric>
#include <sstream>
#include <stdexcept>

#include "rules/theater_commitment.hpp"
#include <set>
using namespace ew4;
using namespace ew4::rules;
namespace fs = std::filesystem;

static std::string text_file(const fs::path& p) {
    auto b = tools::read_file(p);
    return {reinterpret_cast<const char*>(b.data()), b.size()};
}

static void check(bool ok) {
    if (!ok) throw std::logic_error("portfolio contract");
}

int main(int argc, char** argv) try {
    if (argc < 3) return 2;
    std::ios_base::sync_with_stdio(false);
    const fs::path assets = argv[1];
    std::istringstream cat(text_file(assets / "combat-catalog.txt"));
    const auto d = content::read_combat_catalog(cat).definitions;
    const auto content_id = text_file(assets / "content-id.txt");
    for (int a = 2; a < argc; ++a) {
        const fs::path path = argv[a];
        const auto g = persistence::decode_game_save(tools::read_file(path), content_id, d).state;
        const int seat = g.turn.current_country;
        const auto key = (path.stem() == "game" ? path.parent_path().filename() : path.stem()).string();
        CandidateDecision active(seat, true);
        const auto original = evaluate_theater_joint_tree(g.position, d, g.battle, seat);
        if (!original.surge_admitted || g.battle.player_won || g.ai.submitted) {
            std::cerr << "unavailable " << key << ' ' << original.surge_admitted << ' '
                      << bool(g.battle.player_won) << ' ' << bool(g.ai.submitted) << '\n';
            continue;
        }
        std::set<theater_joint_detail::CommitmentKey> distinct;
        for (const auto& c : original.candidates) {
            if (!c.feasible) continue;
            const auto value = theater_joint_detail::commitment_signature(c);
            check(distinct.insert(value).second);
            const auto& [dirs, surge, primary] = value;
            std::cout << key << '\t' << original.info_set_hash << '\t' << seat << '\t' << c.id
                      << '\t' << (c.surge ? 'U' : c.from_widening ? 'W' : 'P') << '\t' << primary;
            for (const auto& [sector, mission, target, priority, cash, industry, food,
                              begin, review, commander, reserve, departures] : dirs) {
                std::cout << '|' << sector << ',' << int(mission) << ',' << target << ',' << priority << ','
                          << cash << ',' << industry << ',' << food << ',' << begin << ',' << review << ',' << commander;
                for (auto id : reserve) std::cout << '+' << id;
                for (auto [id, tile] : departures) std::cout << '@' << id << ',' << tile;
            }
            if (surge) {
                const auto& [who, round, sector, target, approach, defender, vanguard, reserve, prep] = *surge;
                std::cout << '!' << who << ',' << round << ',' << sector << ',' << target << ',' << approach
                          << ',' << defender << ',' << vanguard << ',' << reserve << ',' << prep;
            }
            std::cout << '\n';
        }
        check(distinct.size() == 13);
    }
    return std::cout ? 0 : 1;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
