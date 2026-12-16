"""Reconcile historical model labels and paired 1805 episodes. No game launch."""
from collections import Counter
from fractions import Fraction as Q
from pathlib import Path
import json
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from compare141 import (BINARY_HEADS, KEY, MEAN, RAW, digest, parse_harvest, require,  # noqa: E402
                        response, validate)
from reconcile239 import audit, read  # noqa: E402
from strategy_lab.monitoring import fresh, reliability  # noqa: E402


def calibration(folder, archive):
    record = json.loads(Path(__file__).with_name("error141.json").read_text(encoding="utf8"))["aggregate"]
    table, features, old, new, parts = [(folder/f).read_bytes() for f in
                                        ("natural.tsv", "input.f32", "incumbent.f32", "new.f32", "parts.json")]
    require([digest(b) for b in (table, features, old, new)] ==
            [record[k] for k in ("input", "features", "reference", "candidate")], "changed input")
    require(digest(parts) == "f03cda35995cd98924e1564164737e77a1bd3ae06bafd182539e58023fed674f", "split")
    groups = json.loads(parts)
    fresh(groups["train"], groups["val"], groups["test"])
    rows = parse_harvest(table)
    require(b"".join(RAW.pack(*r["features"]) for r in rows) == features, "feature order")
    keys = groups["test"]
    role = {}
    for source in archive.glob("g*/experiment.tsv"):
        exp, = read(source, True)
        k = int(exp["seed"])
        if k in keys:
            require(k not in role, "not an independent start")
            role[k] = int(exp["seat"])
    require(Counter(role.values()) == Counter({0: 5, 1: 5, 2: 5}), "wrong group")
    selected = {i for i, r in enumerate(rows) if r["seed"] in role}
    data = [r for i, r in enumerate(rows) if i in selected]
    for r in data:
        validate(r)
        require(r["country"] != role[r["seed"]] and 1 <= r["round"] <= 12 and 0 <= r["country"] < 32 and
                0 <= r["sector"] < 19 and r["subfront_idx"] in (0, 1), "wrong window")
    # At most two subfronts per country, sector and round. This is
    # a natural table, so the other axis is valid too. No
    # adjustment to the opportunity denominator based on test results.
    scale = Q(1, 12*32*19*2)
    predictions = [response(raw, selected, len(rows)) for raw in (old, new)]
    estimates = dict(all_rows=len(rows), other_axis=sum(t["primary_subfront"] != t["subfront_idx"] for t in rows),
                     test=len(data), other_test=sum(t["primary_subfront"] != t["subfront_idx"] for t in data))
    for name, field, _ in BINARY_HEADS:
        estimates[name] = []
        for arm in predictions:
            metrics = []
            for k in (None, 0, 1, 2, "primary", "secondary"):
                starts = [s for s in keys if type(k) is not int or role[s] == k]
                issued = [(r["seed"], tuple(r[j] for j in KEY), scale, Q(z[MEAN[name]]), r[field])
                          for r, z in zip(data, arm, strict=True) if r["seed"] in starts and r[field] >= 0
                          and (not isinstance(k, str) or (k == "primary") == (r["primary_subfront"] == r["subfront_idx"]))]
                parts = reliability(starts, issued, (0, Q(1, 4), Q(1, 2), Q(3, 4), 1), Q(1, 20*24))
                count = sum(b.exposure for b in parts)
                require(count > 0 and count == sum(b.labeled for b in parts), "missing labels")
                metrics.append(dict(stratum=k, groups=len(starts), n=len(issued),
                    brier=float(sum(b.exposure*b.brier.empirical.low for b in parts)/count),
                    ece=float(sum(b.exposure*b.signed_error.empirical.absolute().low for b in parts)/count),
                    bins=[dict(groups=b.at_risk, n=int(b.exposure/scale),
                               predicted=None if b.prediction is None else float(b.prediction),
                               observed=None if not b.exposure else float(b.outcome.empirical.low),
                               gap=[float(b.signed_error.population.low), float(b.signed_error.population.high)])
                          for b in parts]))
            estimates[name].append(metrics)
    return estimates


def command(r):
    return [r[k] for k in ("round", "seat", "kind", "source", "target", "card", "offer", "delegated")]


def campaign(path, root, mode, first, second):
    require((root/"experiment.tsv").read_bytes() == (path/"experiment.tsv").read_bytes(), "configuration")
    info, commands, markets, exchanges = audit(path, True)
    seats = [str(first), str(second)]
    info["profiles"] = mode
    info["pair"] = []
    for seat in seats:
        side = [r for r in markets if r["seat"] == seat]
        wars = [i for i in exchanges if seat in (i["seat"], i["defender"])]
        orders = [i for i in commands if i["seat"] == seat]
        def state(v):
            return {k: int(v[k]) for k in ("cities", "units", "strength", "gold", "industry", "food")}
        info["pair"].append(dict(country=side[0]["country"], start=state(side[0]), end=state(side[-1]),
             orders=len(orders), encounters=len(wars),
             loss=sum(int(i["actor_loss"] if seat == i["seat"] else i["victim_loss"]) for i in wars),
             peer_loss=sum(int(i["victim_loss"] if seat == i["seat"] else i["actor_loss"]) for i in wars)))
    direct = [i for i in exchanges if {i["seat"], i["defender"]} == set(seats)]
    info["direct"] = dict(n=len(direct), damage=[sum(int(i["actor_loss"] if seat == i["seat"] else
                                                        i["victim_loss"]) for i in direct) for seat in seats])
    if mode:
        log = read(path.parent/(path.name+".stdout.stderr"))
        charges = [list(map(int, t[1:])) for t in log if t[0] == "M"]
        require([c[0] for c in charges] == [0, 1, 2], "billing")
        for i, a, b in charges:
            require((b > 0 if mode & i else a > 0) and (not a if mode & i else not b), "substitution")
        info["queries"] = [a+b for _, a, b in charges]
    return info, [command(r) for r in commands]


def run(root, archive):
    result = {}
    for key, sides in (("305", (22, 30)), ("0-5", (0, 1)), ("0-11", (0, 1)), ("0-15", (1, 28))):
        base = root.parent/"epoch239/episodes"/key
        paths = [base]+[root/"campaigns"/(key+"_"+str(i)) for i in (1, 2, 3)]
        panel = []
        for i, p in enumerate(paths):
            info, history = campaign(p, base, i, *sides)
            if i == 0:
                original = history
            else:
                k = next((k for k, (a, b) in enumerate(zip(original, history)) if a != b),
                         min(len(original), len(history)))
                info["prefix"] = k
                info["fork"] = [x[k] if k < len(x) else None for x in (original, history)]
            panel.append(info)
        result[key] = panel
    return dict(matches=result, archived=calibration(root.parent/"model141", archive))


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("enable assertions")
    print(json.dumps(run(Path(sys.argv[1]), Path(sys.argv[2])), sort_keys=True, indent=2))
