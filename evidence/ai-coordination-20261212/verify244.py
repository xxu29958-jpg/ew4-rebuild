"""Check public totals and numerically replay the five disclosed calibration panels."""
from itertools import product
from pathlib import Path
import json

if not __debug__:
    raise RuntimeError("assertions required")
d = json.loads(Path(__file__).with_name("signals244.json").read_text(encoding="utf8"))


def compare(label, show, horizon=2):
    (weight, cost, info, cap), rows = d["receipts"][label]
    signal = [show(i, r[0]) for i, r in enumerate(rows)]
    menu = [{cell[0]: cell[horizon] for cell in r[2]} for r in rows]
    n = len(rows)
    groups = {}
    for key, choices in zip(signal, menu, strict=True):
        groups.setdefault(key, set(choices)).intersection_update(choices)
    high = None
    for sequence in product(*groups.values()):
        choice = dict(zip(groups, sequence, strict=True))
        values = sorted(m[choice[s]] for s, m in zip(signal, menu, strict=True))
        assert min(values) >= 0
        mean = sum(values) // n
        tail = sum(values[i // 4] for i in range(n)) // n
        score = int(mean + (tail - mean) * weight + .5) - cost + min(info, cap)
        if high is None or score > high:
            high = score
    return high


def scores(label):
    return [compare(label, f) for f in
            (lambda i, s: 0, lambda i, s: s.split(",")[0], lambda i, s: s, lambda i, s: i)]


assert scores("gbr49-5") == [1590, 1591, 1591, 1591]
assert scores("gbr6-7") == [832, 843, 843, 843]
assert scores("tur6-10") == [650] * 4
assert [compare("mhr6-9", lambda i, s: s, h) for h in (1, 2)] == [254, 216]
assert [compare("mhr6-5", lambda i, s: s, h) for h in (1, 2)] == [248, 217]
assert d["excluded"] == d["first"]["compare"]["replay"] == 2689
for name, size, strict, undecided, elected in [
        ("first", 66, 48, 2, [47, 125]), ("additional", 222, 188, 2, [62, 271])]:
    p = d[name]
    assert p["checked"][0] == p["roots"] == size
    assert p["team"] <= 96 * size and p["tally"]["delta_strict"] == strict
    assert p["tally"]["delta_unpriced"] == undecided
    assert p["tally"]["delta_decided"] <= p["tally"]["delta_has_value"] <= p["plans"]
    assert p["required"][-1] == elected
    assert p["required"][0][0] - p["required"][1][0] == p["tally"]["delta_cut_cells"]
    assert sum(p["menus"].values()) - p["menus"]["hold"] == p["shadow"][0]
    for i in range(2):
        assert p["shadow"][i] >= p["required"][0][i] >= p["required"][1][i] >= elected[i]
    assert not any(value for k, value in p["sets"].items() if k.startswith("s4_"))
    assert p["tally"]["s4_delta_joint"] == p["tally"]["native_joint"]
for name, run in d["runs"].items():
    assert run["code"] == 0 and run["sha"] == d["artifacts"][name]
print("288 comparisons, 748 finalists, 5 numerical cases, 109 selective receipts")
