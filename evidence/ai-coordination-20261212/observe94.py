"""Prepare a stand-alone observer. Run from the checkout and compile only in scratch."""
import argparse
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def once(source, old, new):
    if source.count(old) != 1:
        raise ValueError("Source anchor changed: " + old[:45])
    return source.replace(old, new)


def source(name):
    return (ROOT / "src" / name).read_text(encoding="utf-8")


# Use the production report hook. Keep full keys for matching instead of row ids.
OBSERVER = r"""
    struct Recorded : JointDecisionTrace {
        int label(int i) const {
            const auto& candidate = candidates.at(i);
            const auto key = make_canonical_key(candidate);
            const auto found = study_keys.find(key);
            if (found != study_keys.end()) return found->second;
            const int index = static_cast<int>(study_keys.size());
            study_keys.emplace(key, index);
            return index;
        }
        void record(const search::Trial& t) {
            if (t.after < t.before || t.limit > 96 || t.after > t.limit) throw std::logic_error("cursor");
            trials.push_back(t);
            probes.push_back(last_response);
            last_response = -1;
        }
        void record(const search::Panel& p) { panels.push_back(p); }
        std::vector<search::Trial> trials;
        std::vector<int> probes;
        std::vector<search::Panel> panels;
    } log;
    static_cast<JointDecisionTrace&>(log) = std::move(trace);
    last_response = -1;
    ew4::search::run(model, limits, canonical_count, log);
    int paid = 0;
    std::set<int> labels;
    for (std::size_t i = 0; i < log.candidates.size(); ++i) {
        const auto& c = log.candidates.at(i);
        paid += c.nodes_evaluated;
        if (!c.feasible) continue;
        const int label = log.label(static_cast<int>(i));
        if (!labels.insert(label).second) throw std::logic_error("non-unique proposal");
        std::cout << "C\t" << label << '\t' << c.id << '\t' << (c.surge ? 'U' : c.from_widening ? 'W' : 'P')
                  << '\t' << c.nodes_evaluated << '\t' << c.root_visits << '\t' << c.allocator_stage_reached
                  << '\t' << c.search_horizon << '\t' << c.total_score << '\t' << (&c == log.chosen()) << '\n';
    }
    if (paid != log.nodes_evaluated || paid > 96 || !log.chosen()) throw std::logic_error("billing or winner");
    for (std::size_t j = 0; j < log.trials.size(); ++j) {
        auto& t = log.trials[j];
        std::cout << "T\t" << static_cast<int>(t.phase) << '\t' << t.draw << '\t' << log.label(t.candidate)
                  << '\t' << t.before << '\t' << t.after << '\t' << t.limit << '\t' << t.reused_depth
                  << '\t' << t.value << '\t' << t.complete << '\t' << log.probes[j] << '\n';
    }
    for (const auto& p : log.panels)
        std::cout << "P\t" << static_cast<int>(p.phase) << '\t' << p.draw << '\t' << p.size
                  << '\t' << p.complete << '\n';
    std::cout << "S\t" << log.info_set_hash << '\t' << belief.enemy_sample_seed << '\t' << log.adjudication_mode
              << '\t' << log.nodes_evaluated << '\t' << log.adjudication_panel_draws << '\t'
              << log.adjudication_finalists << '\t' << limits.max_node_budget << '\n';
    trace = std::move(static_cast<JointDecisionTrace&>(log));
"""

DRIVER = r"""
namespace ew4::rules::theater_search {
int observe(int argc, char** argv) {
    namespace fs = std::filesystem;
    if (argc < 4) return 1;
    const fs::path assets = argv[1];
    auto load = [&](const char* name) {
        auto b = tools::read_file(assets / name);
        return std::string(reinterpret_cast<const char*>(b.data()), b.size());
    };
    std::istringstream cat(load("combat-catalog.txt"));
    auto d = content::read_combat_catalog(cat).definitions;
    const auto id = load("content-id.txt");
    audit_gate = std::stoi(argv[2]);
    if (audit_gate != 9 && audit_gate != 1 && audit_gate != 13) throw std::logic_error("gate");
    for (int a = 3; a < argc; ++a) {
        const fs::path path = argv[a];
        const auto g = persistence::decode_game_save(tools::read_file(path), id, d).state;
        const int seat = g.turn.current_country;
        const auto key = (path.stem() == "game" ? path.parent_path().filename() : path.stem()).string();
        if (g.battle.player_won || g.ai.submitted) throw std::logic_error("state");
        study_keys.clear();
        for (int arm : {10, 11}) {
            auto& opt = d.ai_ablation.operator_trial;
            opt = {};
            if (arm == 10) {
                opt.seat = seat;
                opt.override_operators = true;
                opt.mask = 2U;
            }
            CandidateDecision on(seat, true);
            std::cout << "I\t" << key << '\t' << seat << '\t' << arm << '\t' << audit_gate << '\n';
            const auto t = evaluate_theater_joint_tree(g.position, d, g.battle, seat);
            if (t.surge_admitted != (arm == 11)) throw std::logic_error("eligibility");
        }
    }
    return std::cout ? 0 : 1;
}
}
int main(int argc, char** argv) try {
    return ew4::rules::theater_search::observe(argc, argv);
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
"""

PREFIX = r"""
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/theater_joint_tree.hpp"
#include <iostream>
#include <filesystem>
#include <sstream>
#include <stdexcept>
static int audit_gate = 9;
static int last_response = -1;
"""


def generate(folder):
    folder = folder.resolve(strict=True)
    if folder.is_relative_to(ROOT) or any((folder / n).exists() for n in ("audit94.cpp", "bounded_search.hpp",
                                                                         "panel_search.hpp")):
        raise ValueError("use a fresh scratch directory outside the checkout")
    # The driver has its own translation unit. No edits or instrumentation in the game.
    bounded = source("search/bounded_search.hpp")
    panel = source("search/panel_search.hpp")
    panel = once(panel, "static_cast<int>(finalists.size()) * 9)",
                 "(audit_gate == 1 ? static_cast<int>(finalists.size()) + 1 : "
                 "static_cast<int>(finalists.size()) * audit_gate))")
    cpp = source("rules/theater_ismcts.cpp")
    cpp = once(cpp, '#include "search/bounded_search.hpp"', '#include "bounded_search.hpp"')
    cpp = once(cpp, '    ew4::search::run(model, limits, canonical_count, trace);', OBSERVER)
    cpp = once(cpp, "class TheaterModel {", "static std::map<CanonicalCandidateKey, int> study_keys;\nclass TheaterModel {")
    cpp = once(cpp, "        return enumerate_and_simulate_opponent_reactions(board, defs, country, routes, state, base,",
               "        last_response = cursor;\n"
               "        return enumerate_and_simulate_opponent_reactions(board, defs, country, routes, state, base,")
    for filename, data in [("bounded_search.hpp", bounded), ("panel_search.hpp", panel),
                           ("audit94.cpp", PREFIX + cpp + DRIVER)]:
        with (folder / filename).open("x", encoding="utf-8", newline="\n") as f:
            f.write(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scratch", type=Path)
    args = parser.parse_args()
    generate(args.scratch)
