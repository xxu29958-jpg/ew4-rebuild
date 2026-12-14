// Reuse the two #85 boards. Compare the two #91 decision policies with
// G/U enabled on both sides. No enforcement of a particular winning plan.
#include "operator_fixture.hpp"
#include "rules/ai_plan.hpp"
#include "rules/decision_observer.hpp"

using namespace operator_test;

int main() try {
    std::cout << "round\tactors\tpolicy\tseed\tfields\tseeds\tply1\treplay\tply2\tply3"
                 "\thit_first\thit_deep\trank\ttotal\tsrc\tstep\tdst\tkind\n";
    for (int round = 2; round <= 33; ++round) for (bool prep : {false, true}) {
        Fixture f(false, prep);
        auto& g = f.g;
        auto& board = g.position;
        g.battle.round = round;
        g.battle.round_limit = 128;
        f.bind();
        auto& nation = board.countries.at(0);
        nation.front.issued_round = nation.front.reviewed_round = round;
        auto& order = nation.theater_directives.at(0);
        order.committed_round = order.reviewed_round = round;
        nation.observed_contacts[f.intent.defender] = {1, 17, 40, round};
        board.tiles[15].unit->movement = 4;
        if (prep) for (int k = 0; k < 35; ++k) {
            auto& cell = board.tiles[k];
            if (cell.active || board.grid.distance(3, k) != 2) continue;
            cell.active = true;
            cell.country = 1;
            cell.terrain_id = 0;
            cell.movement_cost = 2;
            cell.unit = board.tiles[17].unit;
            cell.unit->identity = allocate_unit_identity(board);
            cell.unit->strength = 1;
            board.countries.at(1).territory_order.push_back(k);
        }
        const CandidateDecision decision(0, candidate_theater_policy(board, g.battle, AiPolicy::enhanced));
        expect(CandidateDecision::active(0), "enhanced build required");
        f.defs.ai_ablation.operator_trial = {};
        f.vis = compute_theater_visibility(board, f.defs, 0);
        const auto belief = build_theater_belief_state(board, f.defs, g.battle, 0, f.vis);
        const auto snapshot = g;
        auto compare = [&](bool legacy) {
            auto defs = f.defs;
            auto& opts = defs.ai_ablation.operator_trial;
            if (legacy) {
                opts.seat = 0;
                opts.oep_reuse_mode = 0;
            }
            expect(opts.effective(0) == 3 && !opts.select_fixture_seed(0), "forced decision");
            OepClusterDiagnostics d;
            const auto plan = plan_oep_tactical_action(board, defs, g.battle, 0, g.bounds,
                {16, {AiCategory::attack}}, &nation.front, f.vis, &belief, &d);
            expect(plan && d.ran_oep && d.wavefront_builds == 1 && d.surge_seeds == 1, "inactive G/U");
            expect(snapshot == g, "state or RNG changed");
            std::cout << round << '\t' << d.cluster_friendly_count << '\t' << (legacy ? "before" : "after")
                      << '\t' << d.seed_hash << '\t' << d.wavefront_builds << '\t' << d.surge_seeds
                      << '\t' << d.total_ply1_evals << '\t' << d.ply1_replays << '\t' << d.total_ply2_evals
                      << '\t' << d.total_ply3_evals << '\t' << d.reused_ply1 << '\t' << d.reused_horizons
                      << '\t' << d.selected_rank << '\t' << d.best_total_score << '\t' << plan->source
                      << '\t' << plan->intermediate << '\t' << plan->destination << '\t' << int(plan->kind) << '\n';
            return d;
        };
        const auto before = compare(true);
        const auto after = compare(false);
        expect(after.seed_hash == before.seed_hash && after.selected_rank >= before.selected_rank,
               "seed changed or an original score was lost");
        expect(after.ply1_replays <= before.ply1_replays &&
               after.total_ply1_evals + after.ply1_replays <= before.total_ply1_evals + before.ply1_replays,
               "a duplicated seed consumed extra work");
    }
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
