"""Export ordered, paired commands and the recorded response through the player handoff."""
from pathlib import Path
import json
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from run199 import dest, local, group, cut, raw, row
from window199 import both


def action(s, y, z):
    home = {t: [r[1:] for r in y[t]] for t in ("D", "R", "Y", "N", "B", "P", "A")}
    home.update(roles=y["U"], arm=s, states=[y[t][0].digest for t in "HJF"],
                rng=[y[t][0].rng for t in "IHJF"])
    after = {t: [r[1:] for r in z[t]] for t in ("B", "N", "A", "F")}
    after.update(rng=[z[t][0].rng for t in "IE"])
    return [home, after]


if __name__ == "__main__":
    evidence = dict(group=group, mask=cut, source=raw, ready=row[4],
                    sides=[action(s, local[s], z) for s, z in zip(local, both, strict=True)])
    with (dest / "public/roles199.json").open("x", encoding="ascii", newline="\n") as f:
        print(json.dumps(evidence, separators=(",", ":")), file=f)
