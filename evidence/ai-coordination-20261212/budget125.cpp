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

// Observation is confined to this executable. The ordinary library and both
// games remain untouched. Use the search event customization point before
// instantiating the 1805 adapter in this translation unit.
#include <deque>

namespace observation {
struct Log {
    std::vector<ew4::search::Trial> events;
    std::vector<ew4::search::Panel> panels;
};
std::deque<Log> pending;
} // namespace observation

namespace ew4::search {
void record_event(rules::JointDecisionTrace&, const Trial& t) {
    if (t.phase == Phase::screen && !t.before) observation::pending.emplace_back();
    observation::pending.back().events.push_back(t);
}
void record_event(rules::JointDecisionTrace&, const Panel& p) {
    observation::pending.back().panels.push_back(p);
}
} // namespace ew4::search
#include "rules/theater_ismcts.cpp"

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
    auto& q = observation::pending;
    check(!q.empty() && sum == t.screen_nodes_spent + t.contender_nodes_spent + t.final_nodes_spent);
    const auto& log = q.front();
    std::cout << "T\t" << name << '\t' << t.info_set_hash << '\t' << t.country << '\t' << mask << '\t' << arm
              << '\t' << t.adjudication_mode << '\t' << t.nodes_evaluated << '\t' << t.screen_nodes_spent
              << '\t' << t.contender_nodes_spent << '\t' << t.final_nodes_spent << '\t' << t.adjudication_panel_draws
              << '\t' << t.adjudication_finalists << rows.str() << '\n';
    int cursor = 0;
    for (const auto& e : log.events) {
        check(e.before == cursor && e.after >= cursor && e.after <= e.limit && e.limit <= 96);
        check(e.candidate >= 0 && static_cast<std::size_t>(e.candidate) < t.candidates.size());
        std::cout << "E\t" << int(e.phase) << '\t' << e.candidate << '\t' << e.draw << '\t' << e.before
                  << '\t' << e.after << '\t' << e.limit << '\t' << e.reused_depth << '\t' << e.value
                  << '\t' << e.complete << '\n';
        cursor = e.after;
    }
    check(cursor == sum);
    for (const auto& p : log.panels)
        std::cout << "P\t" << int(p.phase) << '\t' << p.draw << '\t' << p.size << '\t' << p.complete << '\n';
    q.pop_front();
}

int main(int argc, char** argv) try {
    if (argc < 3) return 2;
    std::ios_base::sync_with_stdio(false);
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
        check(ordinary.size() == 12);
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
            check(observation::pending.empty());
            keys.clear();
            batch.clear();
        };
        for (unsigned mask = 1; mask < (1U << ordinary.size()); ++mask) {
            const int n = std::popcount(mask);
            // Cover every width-eight pool. Immediately below that transition,
            // sample one consecutive window per ordinal, with wraparound.
            bool ring = false;
            if (n == 7) {
                for (int start = 0; start < 12; ++start) {
                    const unsigned bits = 127U << start;
                    ring |= mask == ((bits & 4095U) | (bits >> 12));
                }
            }
            if (n != 8 && !ring) continue;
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
        std::cout.flush();
        std::cerr << key << ' ' << ordinary.size() << '\n';
    }
    return std::cout ? 0 : 1;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
