"""Count realized postconditions on an external, artificial one-reply table."""
import csv
from collections import Counter, defaultdict
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("checks required")


def inspect(path):
    views, rows = {}, defaultdict(dict)
    counts = Counter()
    examples = []
    with path.open(encoding="ascii", newline="") as f:
        for z in csv.DictReader(f):
            a, b, seen, view = (int(z[k]) for k in ("first", "reply", "observed_reply", "view_id"))
            assert z["receipt"] == ("committed" if a == 90 else "in_transit") and b not in rows[a]
            assert 0 <= a < 187 and 0 <= b < 187 and a != b and seen in (-1, b)
            bits = z["actual_bits"]
            assert z["query_bits"] == bits and len(bits) == 187 and set(bits) <= {"0", "1"}
            assert bits[a] == "1" and bits[b] == "0"
            assert z["actual96"] == z["query96"] == bits[96]
            t = int(z["stale"]), int(z["owns"])
            assert t == (int(b == 96), int(b != 96))
            counts[z["receipt"]] += 1
            rows[a][b] = seen, bits
            record = a, seen, t, bits
            assert views.setdefault(view, record) == record
            counts["branches"] += 1
            counts["lost"] += t[0]
            counts["goal"] += bits[96] == "1"
            counts["unseen"] += seen < 0
            if bits[96] == "1":
                assert a == 92
            if a == 92 and b in (94, 95, 96, 98):
                examples.append((a, b, seen, *t, bits[96]))
    assert len(rows) == 19 and all(len(group) == 58 for group in rows.values())
    for a, group in rows.items():
        _, original = group[98]
        for b, (seen, bits) in group.items():
            loss = [i for i in range(187) if bits[i] != original[i]]
            if loss:
                assert b == seen and b in loss and all(bits[i] == "0" for i in loss)
                counts["changed"] += 1
                counts["extra"] += len(loss)
            counts["miss_goal"] += original[96] != bits[96]
    return counts, len(views), examples


if __name__ == "__main__":
    print(*inspect(Path(sys.argv[1])))
