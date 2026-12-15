// Inject after the portfolio has been fixed. Search only. The caller catches
// Stop and never passes an alternative proposal to the game.
    using namespace projection149;
    const auto comparable = [](JointDecisionTrace t) {
        t.nodes_evaluated = t.determinizations_used = t.expanded_nodes = 0;
        t.adjudication_panel_draws = t.final_nodes_spent = 0;
        for (auto& c : t.candidates) {
            c.nodes_evaluated = c.root_visits = c.belief_draws = 0;
            c.opponent_reply_coverage = c.effective_visits = c.risk_support = 0;
        }
        return t;
    };
    JointDecisionTrace matched[2];
    for (int pair = -2; pair < 8; ++pair) {
        for (int step = 0; step < 2; ++step) {
            const int k = ((pair + 2) % 2) ^ step;
            enabled170 = k != 0;
            ReachabilityCache copy = routes;
            TheaterModel local(board, defs, round, country, visible, belief, sectors, reserves, by_id, copy,
                               config, initial);
            auto t = trace;
            using Clock = std::chrono::steady_clock;
            const auto begin = Clock::now();
            ew4::search::run(local, limits, canonical_count, t);
            const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-begin).count();
            if (pair == -2) matched[k] = t;
            if (t != matched[k] || t.nodes_evaluated > 96) throw std::logic_error("unstable search");
            if (pair >= 0)
                out("N",pair,k,t.info_set_hash,t.nodes_evaluated,t.adjudication_panel_draws,t.chosen_candidate_id,ns);
        }
    }
    if (comparable(matched[0]) != comparable(matched[1]))
        throw std::logic_error("changed commitment or result");
    throw Stop{};
