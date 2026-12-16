"""Recount paired searches, including visits that could not vote in a common draw.
Run with Python -B -I -S verify218.py [decisions218.jsonl]. No game files required.
"""

from collections import Counter, defaultdict
from pathlib import Path
import json
import sys


def audit(t):
    c = {row[0]: row for row in t["candidates"]}
    assert len(c) == len(t["candidates"]) and sorted(c) == list(c)
    assert [i for i, v in c.items() if v[7]] == [t["choice"]]
    spent, visits, votes, seen = Counter(), Counter(), Counter(), {}
    panels = {(p, d): (width, ok) for p, d, width, ok in t["panels"]}
    assert len(panels) == len(t["panels"])
    order = defaultdict(list)
    price = Counter()
    for p, i, d, cost, used, v, ok, alias, terminal, restored in t["events"]:
        assert i in c and (p, d, i) not in seen and (p == 0 and d == 0 or (p, d) in panels)
        assert ok in (0, 1) and min(d, cost, terminal, used, restored) >= 0
        if alias != -1:
            assert ok and cost == 0 and restored == 0 and seen[p, d, alias] == (v, 1)
        seen[p, d, i] = (v, ok)
        order[p, d].append(i)
        spent[i] += cost
        price[p] += cost
        visits[i] += ok
        if ok and (p == 0 or panels[p, d][1]):
            votes[c[i][1]] += 1
    assert sum(spent.values()) == t["paid"] <= 96
    assert [price[0], price[3]] == [t["screen"], t["deep"]]
    assert sorted(order[0, 0]) == list(c)
    for i, r in c.items():
        assert [spent[i], visits[i]] == r[2:4] and r[1] in ("P", "W", "U")
    for (p, d), (width, ok) in panels.items():
        batch = order[p, d]
        assert p in (3, 4) and 0 < len(batch) <= width and ok in (0, 1)
        assert ok == int(len(batch) == width and all(seen[p, d, j][1] for j in batch))
        if p == 4:
            assert width == t["finals"] and batch == order[4, 0][: len(batch)]
    assert [d for (p, d), (_, ok) in panels.items() if p == 4 and ok] == list(range(t["draws"]))
    assert [i for i, r in c.items() if r[4] == 3] == sorted(order[4, 0])
    assert t["choice"] in order[4, 0]
    return votes


def compare(record, s):
    a, b = record["before"], record["after"]
    va, vb = audit(a), audit(b)
    for role in "PWU":
        s["complete_" + role] += vb[role] - va[role]
    assert a["screen"] == b["screen"] and a["finals"] == b["finals"] and a["draws"] <= b["draws"]
    assert a["deep"] - b["deep"] == record["forecast"]
    assert a["choice"] == b["choice"]  # observation in this cohort, never a selection rule
    if not record["forecast"]:
        assert a == b
    for c, d in zip(a["candidates"], b["candidates"], strict=True):
        assert c[:2] == d[:2] and c[4:6] == d[4:6] and c[3] <= d[3]
        if a["draws"] == b["draws"] or c[4] != 3:
            assert c[6:] == d[6:]
        s[c[1]] += 1
        s["visits_" + c[1]] += d[3] - c[3]
    prefix = [e for e in a["events"] if e[0] != 4 or e[2] < a["draws"]]
    assert a["events"][: len(prefix)] == prefix
    for i, e in enumerate(prefix):
        f = b["events"][i]
        assert e[:3] + e[4:9] == f[:3] + f[4:9]
        if e[0] == 3:
            assert e[9] == 0 and e[3] == f[3] + f[9]
        else:
            assert e == f
    s["retained"] += len(prefix)
    s["roots"] += 1
    s["controls"] += int(record["forecast"] == 0)
    s["more"] += int(a["draws"] < b["draws"])
    for p in (3, 4):
        s["hits" + str(p)] += sum(e[9] for e in b["events"] if e[0] == p)
    for i, arm in enumerate((a, b)):
        for k in ("paid", "draws"):
            s[k + str(i)] += arm[k]
        s["partial" + str(i)] += sum(1 - ok for p, d, n, ok in arm["panels"])
    if "ablation" in record:
        z = record["ablation"]
        audit(z)
        s["ablations"] += 1
        left, available, credit, second = record["released"]
        assert left + credit == available and credit == record["forecast"]
        assert [c[:2] for c in z["candidates"]] == [c[:2] for c in a["candidates"]]
        if z["finals"] != a["finals"]:
            assert left < 3 * (5 * second + 13) <= available
            s["changed_width"] += 1
        lost = sum(max(0, c[3] - d[3]) for c, d in zip(a["candidates"], z["candidates"], strict=True))
        s["lost"] += lost
        s["any_lost"] += int(lost > 0)
        s["ablation_switch"] += int(a["choice"] != z["choice"])


def verify(path):
    stats = defaultdict(Counter)
    keys = set()
    identities = set()
    for line in path.read_text("utf8").splitlines():
        r = json.loads(line)
        identity = (r["group"], r["index"])
        assert identity not in keys
        keys.add(identity)
        identities.add(r["info"])
        compare(r, stats[r["group"]])
    assert keys and len(identities) == 178
    total = sum(stats.values(), Counter())
    assert (len(keys), total["retained"], total["hits3"], total["hits4"]) == (194, 5680, 1072, 857)
    return dict(groups=stats, total=total, information=len(identities))


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("assertions required")
    path = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_name("decisions218.jsonl")
    print(json.dumps(verify(path), sort_keys=True))
