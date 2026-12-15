"""Add the selected role receipt to 179's pre-search paired portfolio observer."""
import sys
from pathlib import Path
import subprocess
here, repo, out = map(Path, sys.argv[1:])
subprocess.run([sys.executable, "-B", "-I", "-S", here / "make179.py", here, repo, out], check=True)
prior = (out / "country179.cpp").read_text(encoding="utf8")
s = "        snapshot(b,*defs,t.country,true);"
assert prior.count(s) == 1
add = r"""
        for (const auto& c : t.candidates) {
            if (!c.surge) continue;
            const auto& u = *c.surge;
            row("U", c.id, c.id == t.chosen_candidate_id, u.country, u.round, u.sector, u.target,
                u.approach, u.defender, u.vanguard, u.reserve, u.prep);
        }
"""
with (out / "country199.cpp").open("x", encoding="utf8", newline="\n") as f:
    f.write(prior.replace(s, add + s))
