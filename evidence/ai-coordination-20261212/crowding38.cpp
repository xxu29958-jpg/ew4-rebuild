// Offline paired decision probe. Arguments: asset directory and a list of V29 saves, one path per line.
#include "content/combat_catalog.hpp"
#include "file_bytes.hpp"
#include "persistence/game_save.hpp"
#include "rules/ai_candidate.hpp"
#include "rules/theater_joint_tree.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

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
    if (argc != 3)
        return 1;
    const fs::path assets = argv[1];
    std::istringstream cat_in(read_text(assets / "combat-catalog.txt"));
    auto d = content::read_combat_catalog(cat_in).definitions;
    const auto id = read_text(assets / "content-id.txt");
    std::ifstream in(argv[2]);
    if (!in)
        return 9;
    std::string line;
    std::cout << "case\tcap\tcanonical\tordinary\tstage\tnodes10\tnodes11\tustage\tunodes\tuvisits\tordinary_"
                 "missing\tvisits_lost\tdeep_lost\tscores_changed\twinner10\twinner11\tsame\n";
    while (std::getline(in, line)) {
        fs::path file(line);
        auto g = persistence::decode_game_save(tools::read_file(file), id, d).state;
        int seat = g.turn.current_country;
        const auto snapshot = g;
        CandidateDecision active(seat, true);
        if (!computer_turn(g.position, seat))
            return 2;
        for (int cap : {8, 7, 6, 5, 4}) {
            JointSearchConfig cfg{};
            cfg.max_candidates = cap;
            auto &op = d.ai_ablation.operator_trial;
            op = {};
            op.seat = seat;
            op.mask = 2U;
            op.override_operators = true;
            auto off = evaluate_theater_joint_tree(g.position, d, g.battle, seat, cfg);
            op = {};
            auto on = evaluate_theater_joint_tree(g.position, d, g.battle, seat, cfg);
            if (!off.chosen() || !on.chosen() || off.nodes_evaluated > 96 || on.nodes_evaluated > 96)
                return 4;
            const auto u = std::ranges::find_if(on.candidates, [](const auto &c) { return c.surge && c.feasible; });
            auto match = [](const auto &x, const auto &y) {
                return x.surge == y.surge && x.directives == y.directives;
            };
            if (on.nodes_evaluated != on.screen_nodes_spent + on.contender_nodes_spent + on.final_nodes_spent &&
                on.adjudication_mode.starts_with("staged_"))
                return 7;
            if (on.ordinary_shortlist_count != off.ordinary_shortlist_count)
                return 5;
            int n = 0, miss = 0, lost = 0, deep = 0, score = 0;
            for (const auto &x : off.candidates)
                if (x.feasible) {
                    ++n;
                    auto y =
                        std::ranges::find_if(on.candidates, [&](const auto &q) { return q.feasible && match(x, q); });
                    if (y == on.candidates.end()) {
                        ++miss;
                        continue;
                    }
                    if (u != on.candidates.end() && u->allocator_stage_reached == 1 && u->nodes_evaluated == 1 &&
                        on.adjudication_mode.starts_with("staged_") &&
                        (x.root_visits != y->root_visits || x.nodes_evaluated != y->nodes_evaluated ||
                         x.search_horizon != y->search_horizon || x.belief_draws != y->belief_draws ||
                         x.total_score != y->total_score))
                        return 8;
                    if (x.root_visits > y->root_visits)
                        ++lost;
                    if (x.search_horizon > 1 && y->search_horizon <= 1)
                        ++deep;
                    if (x.total_score != y->total_score)
                        ++score;
                }
            if (g != snapshot)
                return 6;
            bool ok = u != on.candidates.end();
            std::cout << file.parent_path().filename().string() << '\t' << cap << '\t' << on.ordinary_shortlist_count
                      << '\t' << n << '\t' << on.adjudication_mode << '\t' << off.nodes_evaluated << '\t'
                      << on.nodes_evaluated << '\t' << (ok ? u->allocator_stage_reached : -1) << '\t'
                      << (ok ? u->nodes_evaluated : -1) << '\t' << (ok ? u->root_visits : -1) << '\t' << miss << '\t'
                      << lost << '\t' << deep << '\t' << score << '\t' << off.chosen()->label << '\t'
                      << on.chosen()->label << '\t' << match(*off.chosen(), *on.chosen()) << '\n';
        }
    }
} catch (std::exception &e) {
    std::cerr << e.what() << '\n';
    return 3;
}
