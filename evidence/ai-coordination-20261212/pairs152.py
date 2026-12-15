from pathlib import Path
from collections import defaultdict, Counter
import json
import hashlib
from compare150 import decode, roles, without
from state147 import read, layout, table, types, text, sha


def replay(out, earlier, control, pairfile, roots):
    old, _ = read(earlier, control)
    variants = {}
    pairs = json.loads(pairfile.read_text(encoding="utf8"))["pairs"]
    by_slot = {(k, int(slot)): entry for kind, k, *info in table(roots) if kind == "C"
               for slot, _, _, entry in [info]}

    saved_ids = {}
    for row in table(control / "96/detail.tsv"):
        if row[0] == "I":
            root = row[1]
        elif row[0] == "R" and row[3] == "1":
            saved_ids[root, int(row[1])] = row[18]
    assert all(hashlib.sha256(v.encode()).hexdigest() == saved_ids[k] for k,v in by_slot.items())
    for info in pairs:
        name, uid = info["input"], info["actor"]
        a, b = (decode(by_slot[name, info[col]]) for col in ("assigned","other"))
        assert not a[2] and not b[2] and without(a,uid) == without(b,uid)
        assert roles(a)[uid][0] == info["sector"] and uid not in roles(b)
        assert info["actual"] == old[name]["N"][0].choice

    def get(name, i):
        g = variants.get((name, i), old[name])
        assert g["N"][0].choice == i
        return g

    basefiles = {(key, g["N"][0].choice): earlier / "states" / (g["F"][0].digest + ".ew4save")
                 for key, g in old.items()}

    def validate(name, i, g):
        original = old[name]
        (start,), (now,), (end,) = (g[z] for z in ("I", "N", "F"))
        assert start[1:] == original["I"][0][1:]
        assert now.info == original["N"][0].info and now.choice == i and now.nodes == 0
        assert g["H"][0].rng == original["H"][0].rng
        assert [r[1:] for r in g["S"]] == [r[1:] for r in original["S"]]
        assert end.why == "advanced" and end.applied == len(g["A"]) and end.rejected == 0
        assert end.first == g["J"][0].digest
        f = out / "variants" / "saves" / (end.digest + ".ew4save")
        assert sha(f) == end.digest
        assert sum(x.count for x in g["D"]) == len(g["R"]) == len({x.uid for x in g["R"]})
        assert all(r.authority and r.eligible and r.sector == r.received for r in g["R"])
        sent = [r for r in g["P"] if r.command >= 0]
        for r, a in zip(sent, g["A"], strict=True):
            assert a.ok and (r.command, r.src, r.dst, r.card) == (a.command, a.src, a.dst, a.card)
        basefiles[name, i] = f
        assert (name, i) in by_slot

    key = None
    for t, full, tick, *row in table(out / "variants" / "events.tsv"):
        if t == "I":
            assert key is None
            name, slot = full.split("@")
            key = (name, int(slot))
            assert key not in variants and key not in basefiles
            g = variants[key] = defaultdict(list)
        assert key and full == f"{key[0]}@{key[1]}"
        g[t].append(types[t](name, int(tick),
                             *(v if f in text else int(v) for f,v in zip(layout[t].split(),row,strict=True))))
        if t == "F":
            validate(*key, g)
            key = None
    assert key is None
    return get, pairs, basefiles


def actions(g):
    return [(a.command, a.src, a.dst, a.card, a.uid) for a in g["A"]]


def diff(g, h, actor):
    paths = [[u[0:4] for u in actions(group) if u[-1] == actor] for group in (g, h)]
    steps = []
    for group in (g, h):
        p = next((p for p in group["P"] if p.uid == actor), None)
        steps.append([p.sector, p.target, p.outcome, p.alternatives] if p else None)
    return {"actor": actor, "actor_commands": paths, "receipts": steps,
            "order_changes": actions(g) != actions(h),
            "resolution_changes": [r[2:] for r in g["A"]] != [r[2:] for r in h["A"]],
            "rng_changes": g["F"][0].rng != h["F"][0].rng,
            "different_save": g["F"][0].digest != h["F"][0].digest}


def main(out, earlier, control, pairfile, roots):
    get, pairs, files = replay(out, earlier, control, pairfile, roots)
    cases = []
    for p in pairs:
        key, actor = p["input"], p["actor"]
        g, h = [get(key, p[side]) for side in ("assigned", "other")]
        assert any(r.uid == actor and r.sector == p["sector"] for r in g["R"])
        assert not any(r.uid == actor for r in h["R"])
        assert g["B"][0] == h["B"][0] and [r for r in g["L"] if r.tick == 1] == [r for r in h["L"] if r.tick == 1]
        assert g["N"][0][8:11] == h["N"][0][8:11]
        result = diff(g, h, actor)
        cases.append(dict(key=key, assigned=p["assigned"], other=p["other"], selected=p["actual"], gap=p["score"],
                          **result))
    return cases, get
