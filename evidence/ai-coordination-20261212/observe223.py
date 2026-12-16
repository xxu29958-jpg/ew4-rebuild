"""Apply an observation-only edit to an existing 218 source.
Use mode 1 for historical, 2 for enabled, 3 for optional-root ablation.
"""

import sys
from pathlib import Path

src, dst = map(Path, sys.argv[1:])
p = src.read_text("utf8")
a = """            const auto t=evaluate_theater_joint_tree(g.position,d,g.battle,seat);
            check(t.info_set_hash == info && int(t.candidates.size()) == n);"""
b = """            auto selected=d;
            if (std::stoi(argv[2])==3) {
                auto& trial=selected.ai_ablation.operator_trial;
                trial.seat=seat;
                trial.override_operators=true;
                trial.mask=2;
                --n;
            }
            const auto t=evaluate_theater_joint_tree(g.position,selected,g.battle,seat);
            check(t.info_set_hash == info && int(t.candidates.size()) == n);"""
if p.count(a) != 1:
    raise ValueError("observer changed")
p = p.replace(a, b).replace("if (std::stoi(argv[2]) == 2) {", "if (std::stoi(argv[2]) >= 2) {")
key = "    int cursor = 0;\n    for (const auto& e : log.events) {"
s = """    for (const auto& c : t.candidates) {
        if (!c.feasible) continue;
        std::cout << "EFFECT\\t"<< c.id <<'\\t'<<c.risk_support<<'\\t'<<c.effective_visits<<'\\t'<< c.belief_draws
                  <<'\\t'<<c.switch_penalty<<'\\t'<<c.binding_determinization<<'\\t'<<audit145::commitment(c)<<'\\n';
    }
"""
if p.count(key) != 1:
    raise ValueError("trace changed")
with dst.open("x", encoding="utf8", newline="\n") as f:
    f.write(p.replace(key, s + key))
