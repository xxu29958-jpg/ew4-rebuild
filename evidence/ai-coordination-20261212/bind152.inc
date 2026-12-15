namespace {
std::string wanted152;
std::uint64_t required152 = 0;
int id152 = -1;
}
namespace ew4::rules::theater_search {
// Only in this research executable. Stop before search, match one previously
// validated complete proposal in the currently legal pool, then return it to
// the normal commit, plan, action and settlement paths.
void replay_choice152(JointDecisionTrace& trace) {
    ensure(trace.info_set_hash == required152 && trace.nodes_evaluated == 0, "unexpected view or paid work");
    const auto& c = trace.candidates.at(id152);
    ensure(c.id == id152 && c.feasible && !c.surge, "lost ordinary candidate");
    auto [rows, u, lead] = theater_joint_detail::commitment_signature(c);
    std::ostringstream buf;
    auto part = [&](const auto&... x) { ((buf << x << ','), ...); buf << '|'; };
    part(lead, rows.size(), bool(u));
    for (const auto& [s, m, t, p, a, b, f, cr, rr, l, assignments, departures] : rows) {
        part(s, int(m), t, p, a, b, f, cr, rr, l, assignments.size(), departures.size());
        for (auto x : assignments) part(x);
        for (auto [x, tile] : departures) part(x, tile);
    }
    ensure(digest(buf.str()) == wanted152, "changed commitment");
    trace.chosen_candidate_id = id152;
}
}
