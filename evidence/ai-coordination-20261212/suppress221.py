"""Generate the no-U first-review observation from the 218 probe in scratch.
Run with the 218 observation source and a new output path. Uses the ordinary
enhanced decision entry. The trial mask is scoped to this review only.
"""

from pathlib import Path
import sys

orig, out = map(Path, sys.argv[1:3])
text = orig.read_text("utf8")
a = """            const auto t=evaluate_theater_joint_tree(g.position,d,g.battle,seat);
            check(t.info_set_hash == info && int(t.candidates.size()) == n);"""
b = """            auto isolated=d;
            auto& op=isolated.ai_ablation.operator_trial;
            check(op.effective(seat)==3U);
            op.seat=seat;
            op.override_operators=true;
            op.mask=2;
            check(op.effective(seat)==2U);
            const auto t=evaluate_theater_joint_tree(g.position,isolated,g.battle,seat);
            check(t.info_set_hash == info && int(t.candidates.size())+1==n);
            check(!t.surge_considered && !t.surge_admitted);
            std::cout << "ROUND\\t" << t.round << '\\n';"""
if text.count(a) != 1:
    raise ValueError("unexpected observer")
with out.open("x", encoding="utf8", newline="\n") as f:
    f.write(text.replace(a, b))
