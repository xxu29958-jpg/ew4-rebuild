"""Reconcile public landing-stage witnesses. This checks the extracts, not private games."""
import csv
from pathlib import Path


def read(name):
    with Path(__file__).with_name(name + "99.tsv").open(encoding="utf-8", newline="") as f:
        rows = list(csv.DictReader(f, delimiter="\t"))
    if not rows or any(None in r or not all(r.values()) for r in rows):
        raise ValueError(name)
    return rows


def require(condition, detail):
    if not condition:
        raise ValueError(detail)


def verify():
    stages, windows, fights = (read(x) for x in ("stages", "windows", "exchanges"))
    cells = {(r["key"], int(r["mask"])): r for r in stages}
    keys = {k for k, _ in cells}
    require(len(stages) == len(cells) == 48 and len(keys) == 6, "factorial coverage")
    waits = set()
    for k in keys:
        actions = []
        for i in range(8):
            r = cells[k, i]
            require(all(r[x] == cells[k, 0][x] for x in ("input", "round", "seat", "anchor", "goal")), k)
            require(len(bytes.fromhex(r["input"])) == 32, "hash")
            waiting = r["outcome"] == "oep_explicit_wait"
            require(r["outcome"] in ("oep_accepted", "oep_explicit_wait"), k)
            require((r["src"] == r["land"]) == waiting and (not waiting or r["target"] == "-1"), k)
            require(int(r["ok"]) == (-1 if waiting else 1), k)
            actions.append((r["src"], r["land"], r["target"]))
        require(actions[0] != actions[7] and actions[0] == actions[1], k)
        if cells[k, 7]["outcome"] == "oep_explicit_wait":
            waits.add(k)
            require(actions == [actions[0]] * 4 + [actions[7]] * 4, k)
    require(waits == {"mix-r26-200", "mix-r61-1720"}, "wait attribution")
    scope = keys - {"mix-r61-1716"}
    runs = {(w["key"], w["version"]) for w in windows}
    require(len(windows) == 10 and runs == {(k, v) for k in scope for v in ("old", "new")}, "windows")
    require(len({(r["key"], r["version"], r["step"]) for r in fights}) == len(fights), "duplicate exchange")
    counted = 0
    for w in windows:
        k, v = w["key"], w["version"]
        require(w["stop"] == "player" and w["rejected"] == "0", k)
        require(w["seat"] == cells[k, 0]["seat"], k)
        outgoing = []
        incoming = []
        for r in fights:
            if r["key"] != k or r["version"] != v:
                continue
            require(r["seat"] != r["owner"] and w["seat"] in (r["seat"], r["owner"]), k)
            require(0 <= int(r["step"]) < int(w["steps"]), k)
            require((r["seat"] == w["seat"]) == (int(r["step"]) < int(w["active_steps"])), k)
            require(min(int(r[x]) for x in ("self_loss", "other_loss")) >= 0, k)
            (outgoing if r["seat"] == w["seat"] else incoming).append(r)
            counted += 1
        require(len(outgoing) == int(w["attacks"]) and len(incoming) == int(w["replies"]), k)
        for group, left, right in ((outgoing, "self_direct", "other_direct"),
                                   (incoming, "other_received", "self_received")):
            for label, key in ((left, "self_loss"), (right, "other_loss")):
                require(sum(int(r[key]) for r in group) == int(w[label]), k)
        require(1 + sum(int(w[x]) for x in ("attacks", "moves", "cards", "waits")) == int(w["active_steps"]), k)
    require(counted == len(fights) == 28, "exchange coverage")
    for v, steps, commands in (("old", 2907, 1116), ("new", 2902, 1118)):
        for name, number in (("steps", steps), ("commands", commands)):
            require(sum(int(r[name]) for r in windows if r["version"] == v) == number, v)
    print("48 stage records, 10 windows and 28 exchanges reconciled")


if __name__ == "__main__":
    verify()
