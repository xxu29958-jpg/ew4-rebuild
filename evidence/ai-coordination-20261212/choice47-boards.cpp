// Use an isolated executable that exposes the existing small-board test helpers.
#define main original_oep_suite
#include "oep_tactics_test.cpp"
#undef main

int standard() try {
    const auto d = make_defs();
    const CandidateDecision active(0, true);
    for (int friends : {1, 2, 3}) for (int town : {0, 1}) for (int hp : {20, 70, 100})
    for (int target : {10, 50, 100}) for (int round : {2, 4, 6, 8}) {
        auto tb = make_board(9, 5, true);
        tb.battle.round = round;
        auto& b = tb.pos;
        if (town) b.tiles[22].construction = ConstructionSnapshot{0, 2, -1, false, 0, 125, 30, 45};
        b.tiles[22].unit = make_unit(b, d, 0, target);
        b.tiles[14].unit = make_unit(b, d, 2, 88);
        b.tiles[21].unit = make_unit(b, d, 2, hp);
        if (friends >= 2) b.tiles[12].unit = make_unit(b, d, 0, 80);
        if (friends >= 3) b.tiles[20].unit = make_unit(b, d, 3, 60);
        FrontOrder order;
        order.target = 22;
        order.sector = 0;
        const AiUnitRequest lead{21, {AiCategory::attack, AiCategory::tactical_move, AiCategory::wait}};
        const auto vis = compute_theater_visibility(b, d, 0);
        OepClusterDiagnostics stats{};
        std::cerr << "CASE\t" << friends << '\t' << town << '\t' << hp << '\t' << target << '\t' << round << '\n';
        const auto plan = plan_oep_tactical_action(b, d, tb.battle, 0, tb.bounds, lead, &order, vis, nullptr, &stats);
        if (!stats.ran_oep || !plan) std::cerr << "NONE\n";
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}

int adjacent() try {
    const auto d = make_defs();
    const CandidateDecision active(0, true);
    for (int friends : {1, 2}) for (int town : {0, 1}) for (int hp : {60, 98})
    for (int target : {14, 74}) for (int round : {1, 5, 9, 13, 17, 21}) {
        auto tb = make_board(9, 5, true);
        tb.battle.round = round;
        auto& b = tb.pos;
        if (town) b.tiles[22].construction = ConstructionSnapshot{0, 2, -1, false, 0, 125, 30, 45};
        b.tiles[22].unit = make_unit(b, d, 0, target);
        b.tiles[13].unit = make_unit(b, d, 0, 72);
        b.tiles[21].unit = make_unit(b, d, 2, hp);
        if (friends >= 2) b.tiles[12].unit = make_unit(b, d, 2, 80);
        FrontOrder order;
        order.target = 22;
        order.sector = 0;
        const AiUnitRequest lead{21, {AiCategory::attack, AiCategory::tactical_move, AiCategory::wait}};
        const auto vis = compute_theater_visibility(b, d, 0);
        OepClusterDiagnostics stats{};
        std::cerr << "CASE\t" << friends << '\t' << town << '\t' << hp << '\t' << target << '\t' << round << '\n';
        const auto plan = plan_oep_tactical_action(b, d, tb.battle, 0, tb.bounds, lead, &order, vis, nullptr, &stats);
        if (!stats.ran_oep || !plan) std::cerr << "NONE\n";
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}

int boundaries() try {
    const auto d = make_defs();
    const CandidateDecision active(0, true);
    for (int friends : {1, 2, 3, 4}) for (int style : {0, 1})
    for (int round : {3, 5, 7, 9}) for (int population : {4, 8, 12, 24})
    for (int mid : {0, 2, 6, 100}) for (int final : {1, 4, 6}) for (int generations : {1, 5}) {
        auto tb = make_board(9, 5, true);
        tb.battle.round = round;
        auto& b = tb.pos;
        if (style) b.tiles[22].construction = ConstructionSnapshot{0, 2, -1, false, 0, 125, 30, 45};
        b.tiles[22].unit = make_unit(b, d, 0, 10*round);
        b.tiles[14].unit = make_unit(b, d, 2, 88);
        b.tiles[21].unit = make_unit(b, d, 2, 104-9*round);
        if (friends >= 2) b.tiles[12].unit = make_unit(b, d, 2, 82);
        if (friends >= 3) b.tiles[20].unit = make_unit(b, d, 3, 60);
        if (friends >= 4) b.tiles[30].unit = make_unit(b, d, 0, 75);
        FrontOrder order;
        order.target = 22;
        order.sector = 0;
        const AiUnitRequest lead{21, {AiCategory::attack, AiCategory::tactical_move, AiCategory::wait}};
        const auto vis = compute_theater_visibility(b, d, 0);
        OepClusterDiagnostics stats{};
        OepClusterConfig cfg{};
        cfg.population_size = population;
        cfg.ply2_mid_gen = generations/2;
        cfg.generations = generations;
        cfg.ply2_mid_elite_count = mid;
        cfg.ply2_elite_count = final;
        std::cerr << "CASE\t" << friends << '\t' << style << '\t' << round << '\t' << population << '\t'
                  << mid << '\t' << final << '\t' << generations << '\n';
        const auto plan = plan_oep_tactical_action(b, d, tb.battle, 0, tb.bounds, lead, &order, vis, nullptr, &stats, cfg);
        if (!stats.ran_oep || !plan) std::cerr << "NONE\n";
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
int main(int argc, char** argv) {
    if (argc == 2) {
        const std::string group = argv[1];
        if (group == "standard") return standard();
        if (group == "adjacent") return adjacent();
        if (group == "boundaries") return boundaries();
    }
    return 2;
}
