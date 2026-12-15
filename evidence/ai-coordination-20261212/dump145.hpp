#include "hook145.hpp"
#include "rules/theater_commitment.hpp"
#include <fstream>

namespace audit145 {
using namespace ew4::rules;
static void emit(std::ostream& os, const Trial& t) {
    os << "E\t" << int(t.phase) << '\t' << t.candidate << '\t' << t.draw << '\t' << t.before
       << '\t' << t.after << '\t' << t.limit << '\t' << t.reused_depth << '\t' << t.value
       << '\t' << t.complete;
    if (t.shared_from >= 0) os << '\t' << t.shared_from;
    os << '\n';
}
static void emit(std::ostream& os, const Panel& p) {
    os << "P\t" << int(p.phase) << '\t' << p.draw << '\t' << p.size << '\t' << p.complete << '\n';
}
static void emit(std::ostream& os, const TreeVisit& v) {
    os << "V\t" << v.attempt.candidate << '\t' << v.attempt.draw << '\t' << v.depth << '\t' << v.reply_cut;
    for (int i : v.spent) os << '\t' << i;
    for (int i : v.choices) os << '\t' << i;
    for (int i : v.keys) os << '\t' << i;
    os << '\n';
}

// Hash the typed, sorted directive set plus the actual leading sector.
// Include the full ordered reserve lists, departures and optional intent.
static std::string commitment(const JointCandidate& c) {
    auto [rows, u, lead] = theater_joint_detail::commitment_signature(c);
    Record h;
    h.part(lead, rows.size(), bool(u));
    for (const auto& [s, m, t, p, a, b, f, cr, rr, l, assignments, departures] : rows) {
        h.part(s, int(m), t, p, a, b, f, cr, rr, l, assignments.size(), departures.size());
        for (auto x : assignments) h.part(x);
        for (auto [x, tile] : departures) h.part(x, tile);
    }
    if (u) h.part(u->country, u->round, u->sector, u->target, u->approach,
                  u->defender, u->vanguard, u->reserve, u->prep);
    return h.hash();
}

static void dump(std::ostream& os, const std::string& key, const JointDecisionTrace& t,
                 const CombatSnapshot& board, int seat) {
    const auto& nation = board.countries.at(seat);
    os << "I\t" << key << '\t' << sink.budget << '\t' << sink.variant << '\t' << sink.calls
       << '\t' << sink.runs << '\t' << sink.prefix << '\t' << sink.stage << '\t' << sink.screen
       << '\t' << sink.probe << '\t' << nation.name << '\t' << nation.theater_directives.size()
       << '\t' << nation.front.sector << '\t' << int(nation.front.mission) << '\t' << nation.front.target;
    for (auto q : sink.gates) os << '\t' << q;
    os << '\n';
    os << "T\t" << t.info_set_hash << '\t' << t.nodes_evaluated << '\t' << t.adjudication_mode << '\t'
       << t.adjudication_panel_draws << '\t' << t.adjudication_finalists << '\t' << t.chosen_candidate_id << '\t'
       << t.surge_considered << '\t' << t.surge_admitted << '\t' << t.screen_nodes_spent << '\t'
       << t.contender_nodes_spent << '\t' << t.final_nodes_spent << '\t' << t.expanded_nodes << '\t'
       << t.determinizations_used << '\t' << t.fell_back_to_local << '\t' << t.fallback_reason << '\n';
    for (auto& e : sink.entries) std::visit([&](auto& x){ emit(os, x); }, e);
    for (const auto& c : t.candidates) {
        os << "R\t" << c.id << '\t' << c.label << '\t' << c.feasible << '\t' << bool(c.surge) << '\t'
           << c.nodes_evaluated << '\t' << c.root_visits << '\t' << c.search_horizon << '\t'
           << c.allocator_stage_reached << '\t' << c.opponent_reply_coverage << '\t'
           << c.base_score << '\t' << c.expected_belief_score << '\t' << c.worst_belief_score << '\t'
           << c.switch_penalty << '\t' << c.total_score << '\t' << c.counteraction_kind << '\t'
           << c.binding_determinization << '\t' << c.anticipated_counter.kind << '\t' << commitment(c)
           << '\t' << c.from_widening << '\t' << c.infeasibility_reason << '\t' << c.risk_support << '\n';
        for (const auto& a : c.directives) {
            os << "D\t" << c.id << '\t' << a.sector << '\t' << int(a.mission) << '\t'
               << a.target << '\t' << a.committed_round << '\t' << a.reviewed_round;
            for (auto unit : a.assigned_reserves) os << '\t' << unit;
            os << '\n';
        }
    }
    os.flush();
    if (!os) throw std::logic_error("audit write");
}
} // namespace audit145
