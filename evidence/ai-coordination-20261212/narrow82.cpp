// Counterfactual portfolios of already legal, naturally generated proposals.
// Keep the original prefix, widening roles, private state and full game rules.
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

static void emit(const JointDecisionTrace& t, const JointDecisionTrace& original,
                 const std::string& name, unsigned mask, int arm) {
    check(t.info_set_hash == original.info_set_hash && t.chosen() && t.nodes_evaluated <= 96);
    int sum = 0;
    std::ostringstream rows;
    for (const auto& c : t.candidates) {
        const auto same = [&](const auto& old) {
            return old.feasible && old.directives == c.directives && old.surge == c.surge;
        };
        check(c.feasible && std::count_if(original.candidates.begin(), original.candidates.end(), same) == 1);
        const auto& before = *std::find_if(original.candidates.begin(), original.candidates.end(), same);
        check(before.from_widening == c.from_widening);
        rows << '\t' << before.id << ',' << (c.surge ? 'U' : c.from_widening ? 'W' : 'P')
             << ',' << c.nodes_evaluated << ',' << c.root_visits << ',' << c.allocator_stage_reached
             << ',' << c.search_horizon << ',' << c.total_score << ',' << (&c == t.chosen());
        sum += c.nodes_evaluated;
    }
    check(sum == t.nodes_evaluated);
    std::cout << name << '\t' << t.info_set_hash << '\t' << t.country << '\t' << mask << '\t' << arm
              << '\t' << t.adjudication_mode << '\t' << t.nodes_evaluated << rows.str() << '\n';
}

int main(int argc, char** argv) try {
    if (argc < 3) return 2;
    const fs::path assets = argv[1];
    std::istringstream cat(text_file(assets / "combat-catalog.txt"));
    const auto d = content::read_combat_catalog(cat).definitions;
    const auto id = text_file(assets / "content-id.txt");
    for (int a = 2; a < argc; ++a) {
        const fs::path path = argv[a];
        const auto g = persistence::decode_game_save(tools::read_file(path), id, d).state;
        const int seat = g.turn.current_country;
        const auto key = (path.stem() == "game" ? path.parent_path().filename() : path.stem()).string();
        CandidateDecision active(seat, true);
        const auto original = evaluate_theater_joint_tree(g.position, d, g.battle, seat);
        if (!original.surge_admitted || g.battle.player_won || g.ai.submitted) {
            std::cerr << "unavailable " << key << ' ' << original.surge_admitted << ' '
                      << bool(g.battle.player_won) << ' ' << bool(g.ai.submitted) << '\n';
            continue;
        }
        std::vector<JointCandidate> ordinary;
        for (const auto& c : original.candidates) if (c.feasible && !c.surge) ordinary.push_back(c);
        check(ordinary.size() >= 7 && ordinary.size() <= 12);
        // Input files were selected from earlier controls by the
        // presence of exactly one legal optional proposal.
        emit(original, original, key, 0, 11);
        std::vector<JointCandidatePool> batch;
        std::vector<unsigned> keys;
        auto flush = [&] {
            if (batch.empty()) return;
            const auto result = evaluate_theater_joint_batch(g.position, d, g.battle, seat, false, std::move(batch));
            check(result.preparations == 1 && result.initial_world_builds == 1);
            check(result.supplied.size() == keys.size() * 2);
            for (std::size_t i = 0; i < result.supplied.size(); ++i)
                emit(result.supplied[i], original, key, keys[i/2], 10 + static_cast<int>(i % 2));
            keys.clear();
            batch.clear();
        };
        for (unsigned mask = 1; mask < (1U << ordinary.size()); ++mask) {
            const int n = std::popcount(mask);
            if (n != 7 && n != 6) continue;
            keys.push_back(mask);
            for (int arm : {10, 11}) {
                auto& pool = batch.emplace_back();
                unsigned next = 0;
                for (const auto& c : original.candidates) {
                    if (!c.feasible) continue;
                    if (c.surge ? arm == 10 : !(mask & (1U << next++))) continue;
                    pool.roots.push_back(c);
                    if (!c.from_widening) ++pool.canonical_count;
                }
                check(static_cast<int>(pool.roots.size()) == n + (arm == 11));
            }
            if (batch.size() >= 64) flush();
        }
        flush();
        std::cerr << key << ' ' << ordinary.size() << '\n';
    }
    return std::cout ? 0 : 1;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
