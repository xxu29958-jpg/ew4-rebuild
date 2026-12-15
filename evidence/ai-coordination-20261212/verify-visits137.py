"""Check logged charge paths without requiring a game build or original archives."""
from collections import Counter, defaultdict
import csv
import hashlib
from pathlib import Path
import sys

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parents[1] / "tools"))
from strategy_lab.visits import Visit, compare_visits
from strategy_lab.competition import Decision, Entry


def audit(source, scores):
    groups = defaultdict(list)
    for r in source:
        pos, m, side, root, *cells = r
        draw, start, limit, end, value, valid, depth, cut, *tail = map(int, cells)
        if len(cells) != 17 or valid not in (0, 1) or cut not in (0, 1):
            raise ValueError("malformed attempt")
        groups[pos, m, side].append(Visit(int(root), draw, start, limit, end, value, bool(valid), depth,
                                         bool(cut), tuple(tail[:3]), tuple(tail[3:6]), tuple(tail[6:])))
    totals = Counter()
    for n, m in sorted({k[:2] for k in groups}):
        args = []
        for s in ("10", "11"):
            k = n, m, s
            paths, r = groups[k], scores[k]
            menu = [list(map(int, r[f].split(","))) for f in ("ids", "paid", "visits", "depth")]
            entries = tuple(Entry(i, 3 if depth == 4 else 2 if used else 1, used, paid, i == int(r["picked"]), i == 8)
                            for i, paid, used, depth in zip(*menu, strict=True))
            count = len(entries)
            args.extend((Decision((n, m, r["seen"]), 96, (count, 0, int(r["total"]) - count),
                                  sum(e.visits > 0 for e in entries), 0, entries), paths))
        totals.update(compare_visits(*args))
    return totals


if __name__ == "__main__":
    path = here / "visits137.tsv"
    data = path.read_bytes().replace(b"\r\n", b"\n")
    if hashlib.sha256(data).hexdigest() != "b712a03ea16ffa5aba999a22deb6fa1ca0dcddd6eb13a00b6205d6667787261c":
        raise ValueError("trace digest")
    rows = list(csv.reader(data.decode("ascii").splitlines(), delimiter="\t"))
    with (here / "narrow136-scores.tsv").open(encoding="ascii") as f:
        info = {(r["position"], r["mask"], r["side"]): r for r in csv.DictReader(f, delimiter="\t")}
    details = audit(rows[1:], info)
    print(dict(sorted(details.items())))
    if details != Counter(
            removed=28, added=10, matched=206, valid=204, new_cut=29, shallower=36, deeper=0,
            fewer_replies=32, changed_reply_key=16, changed_return=39,
            shallower_at_same_stage_and_visits=5, lost_valid=0, gained_valid=2, both_invalid=0):
        raise ValueError("visit accounting changed")
