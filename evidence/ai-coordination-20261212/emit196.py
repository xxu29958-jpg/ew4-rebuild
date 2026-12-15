"""Bind archived trial slots to the original executed-plan identity. No game calls."""
from hashlib import sha256
from pathlib import Path
import json
import sys

if not __debug__:
    raise RuntimeError("enable checks")
sys.path[:0] = [str(Path(__file__).parent), str(Path(sys.argv[21]) / "public"), sys.argv[1]]
from run194 import current, latest, repaired, affected, sequence
from emit194 import item


def recover(v):
    assert v.brief[23] == v.brief[24] == v.brief[25]
    context = [v.brief[1], v.brief[4], v.summary[1], v.brief[11], v.brief[12], v.brief[23]]
    roots = [[int(o[1]), o[18]] for o in v.candidates if o[3] == "1"]
    assert len(set(k for i, k in roots)) == len(roots)
    return context, roots


report = Path(sys.argv[1])
sealed = (report / "requests194.json").read_bytes()
rows = []
for j, *_, arms in json.loads(sealed)["rows"]:
    if arms:
        key = sequence[j]
        assert key in affected
        trials = current[key], latest[key], repaired[key]
        assert json.loads(json.dumps([item(v) for v in trials])) == arms
        x, y, z = map(recover, trials)
        assert x == y == z
        rows.append([j, *x])
assert len(rows) == len(affected) == 79
with Path(__file__).with_name("bindings196.json").open("x", encoding="ascii", newline="\n") as f:
    print(json.dumps(dict(source=sha256(sealed).hexdigest(), rows=rows), separators=(",", ":")), file=f)
print(len(rows), sum(len(r[2]) for r in rows))
