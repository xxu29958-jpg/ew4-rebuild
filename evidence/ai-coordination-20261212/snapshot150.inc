// Reconstruct the canonical commitment identity and preference *before* any search.
// Use the trial's recorded switching charge. It is assigned inside the first transition.
    if (!CandidateDecision::active(country) || limits.max_node_budget != 96)
        throw std::logic_error("wrong route");
    using namespace projection149;
    out("T",country,round,trace.info_set_hash,trace.candidates.size(),canonical_count);
    for (const auto& c : trace.candidates) {
        if (!model.legal(c)) continue;
        const auto adj = risk_adjustment(initial,c);
        auto [rows, u, lead] = theater_joint_detail::commitment_signature(c);
        std::ostringstream buf;
        auto part = [&](const auto&... x) { ((buf<<x<<','),...); buf<<'|'; };
        part(lead, rows.size(), bool(u));
        for (const auto& [s, m, t, p, a, b, f, cr, rr, l, assignments, departures] : rows) {
            part(s, int(m), t, p, a, b, f, cr, rr, l, assignments.size(), departures.size());
            for (auto x : assignments) part(x);
            for (auto [x, tile] : departures) part(x, tile);
        }
        if (u) part(u->country, u->round, u->sector, u->target, u->approach,
                    u->defender, u->vanguard, u->reserve, u->prep);
        out("C",c.id,adj.tail_weight,std::min(adj.information,adj.information_cap),buf.str());
    }
    throw projection149::Stop{};
