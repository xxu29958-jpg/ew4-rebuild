"""Extra checks outside the player's budget. Derive per-order inputs and redo each local effect."""
import sys
from pathlib import Path
import shutil

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here))
from make145 import edit
from witness215 import instrument

root, overlay, dest = map(Path, sys.argv[1:])
shutil.copytree(overlay, dest)
for name in ("algorithms/ordered_terms.hpp", "rules/theater_forward_model.hpp",
             "rules/theater_forward_internal.hpp", "rules/theater_forward_model.cpp"):
    path = dest / "src" / name
    path.parent.mkdir(exist_ok=True, parents=True)
    shutil.copyfile(root / "src" / name, path)
instrument(dest)
forward = dest / "src/rules/theater_forward_model.cpp"
body = edit(forward.read_text(encoding="utf8"), 'std::cout << "AUDIT', 'std::cerr << "AUDIT')
# Directly reconstruct leaves only in the independent terminal pass.
# This projection is score-only. A full transient world is intentionally
# absent from the reused value, but the actor and reaction must agree too.
if dest.name == "leaves":
    body = edit(body, "if (shared) {\n            if (pending)", "if (!shared) {\n            if (pending)")
    body = edit(body, " || rx.world != pending->world ||\n            !parts->matches(direct)", "")
forward.write_text(body, encoding="utf8", newline="\n")
probe = dest / "probe145.cpp"
q = probe.read_text(encoding="utf8")
anchor = "        audit145::sink.start(budget,variant);"
probe.write_text(edit(q, anchor, r"""        std::cerr << "BEGIN\t" << key << '\n';
""" + anchor), encoding="utf8", newline="\n")
unit = dest / "search145.cpp"
code = unit.read_text(encoding="utf8")
at = "        tx.prefix = static_cast<int>(canonical_count);"
s = edit(code, at, at + r"""
        for (const auto& c:trace.candidates) if(c.feasible) {
            for (const auto& a : c.directives) {
                const auto* sec = initial.find(a.sector);
                const auto* officer = sec ? sec->commander : nullptr;
                std::cerr << "ORDER\t" << c.id << '\t' << a.sector << '\t' << int(a.mission)
                          << '\t' << a.target << '\t' << a.priority << '\t' << a.budget_floor.money
                          << '\t' << a.budget_floor.industry << '\t' << a.budget_floor.food
                          << '\t' << a.lead_commander_id << '\t' << a.committed_round << '\t' << a.reviewed_round
                          << '\t' << bool(!sec || sec->player_owned) << '\t' << (sec ? sec->local_funds[0] : 0)
                          << '\t' << (sec ? sec->local_funds[1] : 0) << '\t' << (officer ? officer->lead_commander_id : -1)
                          << '\t' << (officer ? officer->merit_recognition : 0);
                for(auto u:a.assigned_reserves) std::cerr << '\t' << u;
                std::cerr << "\t-";
                for(auto [u, tile]:a.reserve_departures) std::cerr << '\t' << u << '\t' << tile;
                std::cerr << '\n';
            }
        }""")
unit.write_text('#include <iostream>\n' + s, encoding="utf8", newline="\n")
