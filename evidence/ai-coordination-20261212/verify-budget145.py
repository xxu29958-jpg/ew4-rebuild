"""Check public examples of real billing and risk evidence without saves or the game."""
from pathlib import Path
from types import SimpleNamespace
import json
import sys

if not __debug__:
    raise RuntimeError("keep assertions enabled")
here = Path(__file__).resolve().parent
sys.path[:0] = [str(here), str(here.parents[1] / "tools")]
from audit145 import check


def sample(k, x):
    # Only relevant fields of the V29 evidence. No content hashes, observations, or RNG snapshots.
    roots = []
    for i, row in enumerate(x["roots"]):
        o, paid, count, depth, step, base, mean, tail, score, wide, support = map(str, row)
        roots.append(["R", str(i), "-", "1", o, paid, count, depth, step, "-", base, mean, tail, "-",
                      score, "-", "-", "-", str(i), wide, "", support])
    optional = str(int(any(row[4] == "1" for row in roots)))
    m = ["I", k, str(x["cap"]), str(x["mode"]), "1", "1"] + ["-"] * 16 + [optional]
    t = ["T", "-", str(x["n"]), x["stage"], str(x["draws"]), str(x["finalist"]),
         str(x["winner"]), "1", optional, *map(str, x["costs"])]
    b = [k, k] + ["-"] * 20 + ["1" if x["expected"]["applied"] else "-1"]
    z = SimpleNamespace(candidates=roots, meta=m, summary=t, brief=b,
                        prefix=x["prefix"], route=tuple(x["route"]),
                        events=[list(map(str, r)) for r in x["events"]])
    assert dict(check(z)) == x["expected"]


def main():
    records = json.loads((here / "extract145.json").read_bytes())
    assert len(records) == 4
    for k, x in records.items():
        sample(k, x)
    table = json.loads((here / "budget145.json").read_bytes())
    info = table["audit"]
    n = info["ready"]
    assert n == sum(info["gate"].values())
    assert n + info["inactive"] == info["starts"] == info["distinct"]
    identity = table["receipts"]
    assert len(set(r["binary"] for r in identity.values())) == 1
    assert info["actual"] == sum(r["n"] for r in identity.values()) - info["inactive"]
    assert info["logical"] == 15*n
    for b in (48, 96, 192, 384, 768):
        arm = table[str(b)]
        for name in ("natural", "fixed", "routed"):
            a = arm[name]
            assert a["decisions"] == n == a["panel"] + a["tree"]
            assert a["ordinary"] == a["ordinary_support"] + a["missing_prefix"] + a["missing_wide"]
            assert a["rows"] == a["legal"] + a["rejected"]
            assert a["ordinary"] + a["optional"] == a["legal"] == a["screen"]
            assert a["paid"] == b*n-a["unspent"] == a["screen"]+a["contender"]+a["final"]
        for name in ("base-natural", "base-routed", "natural-fixed", "fixed-routed"):
            a = arm[name]
            for direction in ("to_", "from_"):
                assert sum(v for k,v in a.items() if k.startswith(direction)) == n
                assert a[direction+"selected"] == n - a["changed"]
            assert a["changed"] - a["same_cmd_change"] == a["command"] - a["same_choice_cmd"]
        assert not (arm["fixed-routed"]["pool"] or arm["base-routed"]["portfolio"])
        assert arm["routed"]["ordinary"] == arm["fixed"]["ordinary"] == table["96"]["natural"]["ordinary"]
    print("Verified four real searches and 15 sets of arithmetic checks")


if __name__ == "__main__":
    main()
