"""Build a self-contained viewer from the public paired records in 06f202a.
Usage: python -I -B -S budget219.py [DATA_DIRECTORY] [DESTINATION]
"""

from pathlib import Path
import sys
import json
import hashlib

here = Path(__file__).resolve().parent
root = Path(sys.argv[1]) if len(sys.argv) > 1 else here
target = Path(sys.argv[2]) if len(sys.argv) > 2 else Path("budget.html")
sys.path.insert(0, str(here))
from verify218 import verify

if not __debug__:
    raise RuntimeError("assertions required")
facts = root / "decisions218.jsonl"
summary = verify(facts)
items = [json.loads(line) for line in facts.read_text("utf8").splitlines()]
details = json.loads((root / "turns218.json").read_text("utf8"))
assert len(details) == len(set(t["key"] for t in details)) == 16 and set(t["key"] for t in details) <= {
    r["group"] + "-" + str(r["index"]) for r in items
}
assert [sum(sum(t[k].values()) for t in details) for k in ("own", "others")] == [303, 4128]
assert summary["total"]["lost"] == 14 and summary["total"]["any_lost"] == 4
data = json.dumps(dict(inputs=items, follow=details), separators=(",", ":")).replace("<", "\\u003c")
template = (here / "budget219.html.in").read_text("utf8")
assert template.count("@@REV@@") == 1 and template.count("@@DATA@@") == 1
out = template.replace("@@REV@@", "06f202a").replace("@@DATA@@", data).encode("utf8")
if target.is_file():
    if target.read_bytes() != out:
        raise FileExistsError("different contents")
else:
    with target.open("xb") as f:
        f.write(out)
print(len(out), hashlib.sha256(out).hexdigest())
