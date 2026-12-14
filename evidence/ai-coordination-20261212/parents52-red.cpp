#define main old_oep_tests
#include "oep_tactics_test.cpp"
#undef main
namespace {
void test_parent_feedback(const CombatDefinitions& defs) {
    // Identical entries in the population used two different scores after
    // one had already been evaluated against a reply. The shallow copy
    // excluded a different parent. Keep the original action and search caps.
    const CandidateDecision active(0, true);
    auto tb = make_board(9, 5, true);
    tb.battle.round = 1;
    auto& b = tb.pos;
    b.tiles[22].unit = make_unit(b, defs, 0, 57);
    b.tiles[14].unit = make_unit(b, defs, 2, 88);
    b.tiles[21].unit = make_unit(b, defs, 0, 60);
    b.tiles[12].unit = make_unit(b, defs, 0, 80);
    FrontOrder order;
    order.target = 22;
    order.sector = 0;
    const AiUnitRequest lead{21, {AiCategory::attack, AiCategory::tactical_move, AiCategory::wait}};
    const auto vis = compute_theater_visibility(b, defs, 0);
    const auto before = b;
    OepClusterDiagnostics d{};
    const auto plan = plan_oep_tactical_action(b, defs, tb.battle, 0, tb.bounds, lead, &order,
                                               vis, nullptr, &d);
    check(plan && d.ran_oep && d.cluster_friendly_count == 2 && d.cluster_enemy_count == 2 && b == before,
          "Expected the unmodified two-on-two parent comparison");
    check(d.best_ply1_score == 156 && d.best_ply2_delta == -84 && d.selected_rank == 85,
          "A shallow copy bypassed the known reply in the breeding pool");
    check(d.total_ply1_evals + d.ply1_replays <= 64 && d.ply1_replays <= 9 &&
          d.total_ply2_evals <= 10 && d.total_ply3_evals <= 10,
          "Parent selection exceeded the configured proposal or reply budget");
    apply_plan(tb, defs, 0, *plan);
}
}
int main() try {
    test_parent_feedback(make_defs());
    return 0;
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
