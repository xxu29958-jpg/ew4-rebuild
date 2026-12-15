// Only the requested common first sample. Stop before any further search or live decision.
    using namespace projection149;
    if (!limits.staged || !CandidateDecision::active(country) || limits.max_node_budget != 96)
        throw std::logic_error("search settings");
    const auto first = model.draw(model.observed(), 0);
    for (int i : projection151::slots()) {
        auto c = trace.candidates.at(i);
        if (!model.legal(c)) throw std::runtime_error("illegal");
        std::vector<std::string> notes;
        const auto result = model.play(first, c, notes);
        const auto raw = result.second;
        projection151::mark(13, raw);
        std::cout << std::setprecision(17) << "V\t" << key << '\t' << trace.info_set_hash << '\t' << i
                  << '\t' << raw << '\t' << c.switch_penalty;
        for (double x : projection151::entries) std::cout << '\t' << x;
        std::cout << '\n';
        for (const auto& dir : c.directives) {
            const auto& s = *result.first.find(dir.sector);
            if (s.player_owned) throw std::runtime_error("authority");
            const auto& syn = *s.commander;
            out("L", i, dir.sector, dir.target, dir.assigned_reserves.size(),
                syn.lead_commander_id, syn.command_alignment, syn.experience_stability, syn.merit_recognition,
                syn.nobility_weight, int(syn.traits.reserve_threshold), int(syn.traits.concentration_bias),
                s.commander_attack_mod, s.commander_defense_mod,
                s.committed_in_strength, s.uncommitted_reserve_strength, s.min_reserve_eta);
        }
    }
    throw projection149::Stop{};
