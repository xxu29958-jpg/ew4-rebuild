"""Summarize checksummed B0/B1 runs without rerunning a search or publishing private saves."""
from collections import Counter
import json
from pathlib import Path
from statistics import median
import sys

if not __debug__:
    raise RuntimeError("keep assertions enabled")
here = Path(__file__).resolve().parent
if __name__ == "__main__":
    sys.path[:0] = [str(here), str(Path(sys.argv[2]) / "tools")]
from audit145 import check_arm
from run145 import collect


def ordinary(x):
    return {r[18] for r in x.candidates if r[3:5] == ["1", "0"]}


def phase(x, root):
    if root not in {r[18] for r in x.candidates if r[3] == "1"}:
        return "missing"
    if root == x.chosen:
        return "selected"
    if root in x.eligible:
        return "final_other"
    if root in x.accepted:
        return "eliminated"
    if root in x.tried:
        return "incomplete"
    return "screen_only"


def diff(before, after):
    """Within-pair changes. Locate the right-hand winner inside the left-hand search."""
    assert before.keys() == after.keys()
    total = Counter()
    for k, a in before.items():
        b = after[k]
        ca, cb = a.brief[21], b.brief[21]
        old, new = ordinary(a), ordinary(b)
        selected = b.chosen != a.chosen
        total.update(dict(
            n=1, pool=a.pool != b.pool, portfolio=a.route != b.route, staged=a.route[0] != b.route[0],
            probe=a.route[2] != b.route[2], before_only=len(old-new), after_only=len(new-old),
            common=len(old & new), lost_support=len((a.accepted-b.accepted) & new & old),
            gained_support=len((b.accepted-a.accepted) & new & old), changed=selected,
            label=a.candidates[int(a.brief[19])][2] != b.candidates[int(b.brief[19])][2],
            front=a.meta[12:15] != b.meta[12:15], command=ca != cb,
            transition=(ca == "-") != (cb == "-"), same_cmd_change=ca == cb and selected,
            same_choice_cmd=ca != cb and not selected, rng1=a.brief[24] != b.brief[24],
            rng2=a.brief[25] != b.brief[25], plan=a.brief[26] != b.brief[26],
            settlement=a.brief[27] != b.brief[27]))
        total["to_" + phase(a, b.chosen)] += 1
        total["from_" + phase(b, a.chosen)] += 1
    assert sum(n for k, n in total.items() if k.startswith("to_")) == total["n"]
    assert total["changed"] + total["to_selected"] == total["n"]
    return total


def aggregate(q):
    controls, arms = collect(q)
    ref = arms[96][0]
    check_arm(ref)
    checked, used = {}, Counter()
    for d in q.iterdir():
        f = d / "identity.json"
        if d.is_dir() and f.exists() and (d.name == "96" or d.name.split("-")[0].isdigit()):
            r = json.loads(f.read_text(encoding="utf-8"))
            checked[d.name] = r
            assert r["mass"] == 0
            used["runs"] += r["n"]
    results = {"receipts": checked}
    unique = set()
    for b, (a, f, t) in sorted(arms.items()):
        result = {}
        for name, arm in zip(("natural", "fixed", "routed"), (a, f, t)):
            unique.update(id(x) for x in arm.values())
            s = check_arm(arm)
            s.update(decisions_missing_any=sum(x.stats["ordinary_screen"] > 0 for x in arm.values()),
                     unmatched_prefix=sum(x.stats["missing_prefix"] > 0 for x in arm.values()),
                     inputs_paid_in_full=sum(int(x.brief[14]) == b for x in arm.values()))
            result[name] = s
        for name, l, r in [("base-natural", ref, a), ("natural-fixed", a, f),
                           ("fixed-routed", f, t), ("base-routed", ref, t)]:
            result[name] = diff(l, r)
        results[str(b)] = result

    inactive = len(controls) - len(ref)
    assert used["runs"] == len(unique) + inactive
    assert all(x.brief[22] == ("1" if x.brief[21] != "-" else "-1") for x in controls.values())
    first = Counter()
    for x in ref.values():
        line = tuple(map(int, x.meta[15:]))
        assert line[0] == 1
        for i, label in zip((2, 3, 4, 5, 7), ("no_u_lead", "no_vanguard", "no_reserve",
                                            "no_attempt", "no_forecast")):
            if not line[i]:
                first[label] += 1
                break
        else:
            first["admitted"] += 1

    results["audit"] = dict(
        actual=len(unique), logical=len(ref)*3*len(arms), inactive=inactive,
        actual_paid=sum(x.stats["paid"] for opts in arms.values()
                        for x in {id(x): x for arm in opts for x in arm.values()}.values()),
        starts=len(controls), distinct=len({x.brief[1] for x in controls.values()}),
        ready=len({x.brief[4] for x in ref.values()}),
        applied=sum(x.brief[22] == "1" for x in controls.values()),
        median_export_ns=median(int(x.brief[29]) for x in controls.values()),
        rejections=Counter(r[20] for x in ref.values() for r in x.candidates if r[3] == "0"),
        gate=first)
    return results


if __name__ == "__main__":
    payload = aggregate(Path(sys.argv[1]))
    with Path(sys.argv[3]).open("x", encoding="utf-8", newline="\n") as f:
        json.dump(payload, f, sort_keys=True, indent=2)
        f.write("\n")
