"""Re-use the 238 monitor. Check the new publication time against the entry prior."""
from hashlib import sha256
from pathlib import Path
import sys

p = Path(sys.argv[1]).read_text(encoding="utf8")
assert sha256(p.encode()).hexdigest() == "939d241eb671ea0e9e3b4867359dd03777081729175f91974c67cc408aa336ca"
for old, new in (
    ("int reviews{}, calls{}", "const CombatCountrySnapshot* input{};\n    int reviews{}, calls{}"),
    ("n.sector_posture_prior == t.sector_posture_priors",
     "n.sector_posture_prior == input->sector_posture_prior"),
    ("m.defs = &d;", "m.defs = &d;\n            m.input = &orig_n;"),
    ("arm <= 3", "arm <= 0"),
    ("if (arm && !(variants & (1U << arm))) continue;", 'check(!variants, "no erasure");'),
):
    assert p.count(old) == 1
    p = p.replace(old, new)
with Path(sys.argv[2]).open("x", encoding="utf8", newline="\n") as f:
    f.write(p)
