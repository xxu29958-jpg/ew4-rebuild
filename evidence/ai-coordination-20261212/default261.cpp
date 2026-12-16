#define main archived_counterplay
#include "player_counterplay_test.cpp"
#undef main
int main() try {
    const auto defs=make_defs();
    test_coupled_dbn_cross_sector_inference(defs);
    test_player_feint_and_recon_re_pivot(defs);
    test_supply_cut_and_flank_seam_counterplay(defs);
    test_allied_redeployment_and_enemy_samples(defs);
    test_coalition_morale(defs);
    test_coalition_orders(defs);
    test_shared_naval_objective(defs);
    if constexpr (CandidateDecision::built) {
        const CandidateDecision active(0,true);
        test_coalition_orders(defs);
        test_shared_naval_objective(defs);
    }
    test_dedup_preserves_distinct_priority_and_budget_floors(defs);
    std::cout<<"Passed default-budget player counterplay paths\n";
    return 0;
} catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
