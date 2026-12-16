"""Extend parents52-capture.cpp to include national candidates in caller order."""

from pathlib import Path
import sys

source, dest = map(Path, sys.argv[1:])
code = (source / "parents52-capture.cpp").read_text("utf8")
for old, new in [
    ("struct Record52 final", "std::string current229;\nstruct Record52 final"),
    ("        Record52 record;", "        current229=key;\n        Record52 record;"),
    (
        "        nodes=trace.nodes_evaluated;",
        r"""        nodes=trace.nodes_evaluated;
        std::cerr << current229 << "\troot\t" << trace.info_set_hash << '\t' << trace.chosen_candidate_id
                  << '\t' << trace.screen_nodes_spent << '\t' << trace.contender_nodes_spent
                  << '\t' << trace.final_nodes_spent << '\t' << trace.adjudication_mode
                  << '\t' << trace.fallback_reason << '\t' << trace.surge_considered
                  << '\t' << trace.surge_admitted << '\t' << trace.candidates.size() << '\n';
        for (const auto& sec : trace.summaries)
            std::cerr << current229 << "\tsector\t" << sec.sector << '\t' << int(sec.suggested_mission)
                      << '\t' << sec.target_tile << '\n';
        for (const auto& c : trace.candidates) {
            std::cerr << current229 << "\toption\t" << c.id << '\t' << c.label << '\t' << c.feasible
                      << '\t' << c.nodes_evaluated << '\t' << c.root_visits << '\t' << c.belief_draws
                      << '\t' << c.opponent_reply_coverage << '\t' << c.effective_visits
                      << '\t' << c.search_horizon << '\t' << c.risk_support
                      << '\t' << c.base_score << '\t' << c.total_score
                      << '\t' << c.expected_belief_score << '\t' << c.worst_belief_score
                      << '\t' << c.from_widening << '\t' << c.infeasibility_reason;
            for (const auto& d : c.directives) {
                std::cerr << '\t' << d.sector << ',' << int(d.mission) << ',' << d.target << ','
                          << d.priority << ',' << d.committed_round << ',' << d.reviewed_round;
                for (const auto u : d.assigned_reserves) std::cerr << ',' << u;
            }
            std::cerr << '\n';
        }""",
    ),
]:
    if code.count(old) != 1:
        raise ValueError(old)
    code = code.replace(old, new)
dest.open("x", encoding="utf8", newline="\n").write(code)
