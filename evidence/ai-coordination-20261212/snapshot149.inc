// Only inspect the existing first layer. Stop before the second search layer or any decision.
    if (!CandidateDecision::active(country) || limits.max_node_budget != 96)
        throw std::logic_error("wrong route");
    using namespace projection149;
    out("T",country,round,trace.info_set_hash,trace.candidates.size(),canonical_count);
    // The two schedulers do not use the same input to the first transition.
    const auto first = limits.staged ? model.draw(model.observed(),0) : initial;
    auto inspect_first = [&](JointCandidate& c) {
        return screen_candidate_ply1(board,defs,round,country,visible,first,reserves,by_id,routes,config,c);
    };
    for (const auto& root : trace.candidates) {
        if (!model.legal(root)) continue;
        auto c = root;
        const auto post = inspect_first(c);
        if (!post.screened) throw std::logic_error("missing screen");
        for (const auto& d : c.directives) {
            const auto* before = first.find(d.sector);
            const auto* after = post.world.find(d.sector);
            if (!before || !after || after->player_owned) throw std::logic_error("no sector");
            const auto local = sector_funds(board,country,d.sector);
            const bool present = d.target >= 0 && d.target < board.grid.tile_count();
            const bool seen = present && is_tile_directly_visible(board,visible,d.target);
            const auto* cell = present ? &board.tiles.at(d.target) : nullptr;
            const bool pub = cell && (seen || cell->terrain_id != 1 || cell->construction);
            const int owner = pub ? cell->country.value_or(-1) : -1;
            const int force = seen && cell->unit ? cell->force_country().value_or(-1) : -1;
            const bool hostile = force>=0 && countries_hostile(board,country,force);
            const int idx = after->primary_subfront;
            const auto& pre = before->sim_subfronts.at(idx);
            const auto& ssf = after->sim_subfronts.at(idx);
            const auto& sf = ssf.state;
            int other = -1;
            int below = -1;
            if (after->subfront_count == 2) {
                const auto& s = after->sim_subfronts.at(1-idx);
                other = s.state.key_city_tile;
                below = s.state.target_tile;
            }
            int funded = post.post_action_eval;
            float hold = ssf.p_front_hold;
            if (d.budget_floor.money > local.money || d.budget_floor.industry > local.industry) {
                // Sensitivity only. One sector's request clipped to current availability on a separate copy.
                auto test = root;
                for(auto& dir:test.directives) if(dir.sector == d.sector) {
                    dir.budget_floor.money = std::min(dir.budget_floor.money,local.money);
                    dir.budget_floor.industry = std::min(dir.budget_floor.industry,local.industry);
                }
                const auto clipped = inspect_first(test);
                funded=clipped.post_action_eval;
                hold=clipped.world.find(d.sector)->sim_subfronts.at(idx).p_front_hold;
            }
            out("S",c.id,c.base_score,d.sector,int(d.mission),d.target,d.committed_round,d.reviewed_round,
                d.assigned_reserves.size(),d.budget_floor.money,d.budget_floor.industry,
                local.money,local.industry, owner,seen,force,hostile,
                present && is_target_known_non_hostile(board,country,visible,d.target),
                classify_observed_city_ownership(board,country,visible,d.target)==ObservedCityOwnership::non_city,
                before->own_strength,before->allied_strength,before->enemy_strength,before->best_attack_target,
                pre.state.target_tile,pre.target_unobserved_prior,pre.state.key_city_tile,pre.state.own_strength,
                pre.state.allied_strength,pre.state.enemy_strength,sf.own_strength,sf.enemy_strength,
                sf.target_tile,sf.attack_target_value,ssf.target_unobserved_prior,sf.key_city_tile,sf.city_threatened,
                ssf.p_siege_capture,ssf.advance_momentum_f,ssf.target_captured,ssf.p_front_hold,ssf.key_city_held,
                other,below,funded,hold);
        }
    }
    throw projection149::Stop{};
