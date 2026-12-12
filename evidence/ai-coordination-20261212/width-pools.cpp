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
    const fs::path assets = argv[1];
    std::istringstream catalog(read_text(assets / "combat-catalog.txt"));
    const auto defs = content::read_combat_catalog(catalog).definitions;
    const auto content = read_text(assets / "content-id.txt");
    std::cout << "checkpoint\tseat\tordinary\trejected\tsurge\tmode\tnodes\twinner\tclean_mode\tpadded_"
                 "mode\tclean_nodes\tpadded_nodes\tclean_winner\tpadded_winner\tdiagnostic_cost\troots_"
                 "equal\trng_equal\tpreparations\tworlds\n";
    for (int i = 2; i < argc; ++i) {
        const fs::path f = argv[i];
        const auto game = persistence::decode_game_save(tools::read_file(f), content, defs).state;
        int seat = game.turn.current_country;
        CandidateDecision scope(seat, true);
        const auto before = game;
        auto base = evaluate_theater_joint_tree(game.position, defs, game.battle, seat);
        auto eligible = base.candidates;
        eligible.resize(static_cast<size_t>(base.ordinary_shortlist_count));
        const auto rejected =
            std::erase_if(eligible, [](auto &c) { return !c.feasible || c.surge.has_value(); });
        if (eligible.size() > 7)
            eligible.resize(7);
        auto expanded = eligible;
        expanded.emplace_back();
        auto result = evaluate_theater_joint_batch(game.position, defs, game.battle, seat, false,
                                                   {{eligible, eligible.size()}, {expanded, expanded.size()}});
        const auto &a = result.supplied.at(0);
        const auto &b = result.supplied.at(1);
        bool same = a.chosen_candidate_id == b.chosen_candidate_id && a.info_set_hash == b.info_set_hash &&
                    a.nodes_evaluated == b.nodes_evaluated &&
                    std::equal(a.candidates.begin(), a.candidates.end(), b.candidates.begin());
        std::cout << f.stem().string() << '\t' << seat << '\t' << base.ordinary_shortlist_count << '\t'
                  << rejected << '\t' << base.surge_admitted << '\t' << base.adjudication_mode << '\t'
                  << base.nodes_evaluated << '\t' << base.chosen_candidate_id << '\t' << a.adjudication_mode
                  << '\t' << b.adjudication_mode << '\t' << a.nodes_evaluated << '\t' << b.nodes_evaluated
                  << '\t' << a.chosen_candidate_id << '\t' << b.chosen_candidate_id << '\t'
                  << b.candidates.back().nodes_evaluated << '\t' << same << '\t' << (game == before) << '\t'
                  << result.preparations << '\t' << result.initial_world_builds << '\n';
    }
} catch (std::exception &e) {
    std::cerr << e.what() << '\n';
    return 3;
}
