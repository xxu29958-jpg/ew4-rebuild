"""Audit recorded decisions. No simulator, client, case-specific policy or external dependencies."""

import hashlib
import json
import re
from copy import deepcopy

if not __debug__:
    raise RuntimeError("run without -O")
import csv
import sys
from collections import defaultdict
from pathlib import Path

folder = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent


def read(name):
    return list(csv.DictReader((folder / name).read_text("utf8").splitlines(), delimiter="\t"))


raw = read("release206-steps.tsv")
reserved = {
    (d["cycle"], d["seat"], i): d
    for d in read("release206-directives.tsv")
    for i in d["reserves"].split(",")
    if i != "-"
}


def slot(d):
    return d["cycle"], d["seat"], d["unit"]


active = {slot(d) for d in raw if d["accepted"] == "1" and int(d["unit"])}
wait = [d for d in raw if d["mode"] == "6" and slot(d) in reserved and slot(d) not in active]
close = [d for d in wait if int(d["closer"])]


def before(d):
    return max(
        (
            v
            for v in raw
            if d["cycle"] == v["cycle"] and int(v["tick"]) <= int(d["tick"]) and int(v["reviews"])
        ),
        key=lambda v: int(v["tick"]),
    )


here = Path(__file__).resolve().parent


def read_rows(name):
    return [json.loads(x) for x in (here / (name + "226.jsonl")).read_text("utf8").splitlines()]


def digest(v):
    return hashlib.sha256(json.dumps(v, separators=(",", ":")).encode()).hexdigest()


def identity(d):
    return int(d["cycle"]), int(d["tick"])


reviews = {identity(d): d for d in read("release220-reviews.tsv")}
steps = {identity(d): d for d in wait}
starts = {identity(before(d)) for d in wait}
assert len(raw) == 1215 and len(reserved) == 98 and len(active & reserved.keys()) == 81
assert len(steps) == len(wait) == 17 and len(close) == 7 and len(starts) == 15


def sources(rows):
    got = set()
    count = 0
    for c, k, n, source, h in rows:
        key = c, k
        assert key in starts - got and re.fullmatch("[a-f0-9]{64}", source)
        got.add(key)
        review = reviews[key]
        g = [dict(y) for y in raw if y["cycle"] == str(c) and k <= int(y["tick"]) < k + n]
        assert len(g) == n and int(review["nodes"]) <= 96 and (c, k + n - 1) in steps
        for row in g:
            assert row["seat"] == review["seat"]
            row["round"] = review["battle_round"]
        g[0]["nodes"] = review["nodes"]
        assert digest(g) == h
        count += n
    assert got == starts and count == 177


def nd(x):
    return int(x + (0.5 if x >= 0 else -0.5))


def score(a, b, c, total, second, third, delta, rank, weight):
    assert second in (0, 1) and third in (0, 1)
    assert (second or not b) and (third or not c)
    assert total == a + nd(0.85 * b) + nd(0.45 * c)
    assert weight or not delta
    assert rank == (total * 1024 * weight + delta if weight else total)


def split(events):
    p = defaultdict(list)
    for tag, *row in events:
        p[tag].append(row)
    return p


def alone(event):
    return all(gene.split(",")[3] == "0" for gene in event[14:] if gene.split(",")[0] != "0")


def check(record):
    (c, t), k, cut, events, a = record
    d = steps[c, t]
    directive = reserved[slot(d)]
    assert identity(before(d)) == (c, k) and re.fullmatch("[a-f0-9]{64}", cut)
    p = split(events)
    (o,) = p["O"]
    (b,) = p["B"]
    (tier,) = p["T"]
    assert b[:3] == [d["seat"], d["src"], d["unit"]] == tier[:2] + [d["unit"]]
    assert (
        b[5:8]
        == [d["sector"], d["mission"], d["target"]]
        == [directive[x] for x in ("sector", "mission", "target")]
    )
    assert b[9:13] == [d["reserve"], "1", d["planner"], "joint_tree"] and tier[6] == d["guard"]
    assert o[:8] == [d["oep"], d["anchor"], d["unit"], d["sector"], d["target"], d["mission"], "1", tier[2]]
    assert d["src"] == d["anchor"] == d["dst"] and d["same_rng"] == "1" and d["assigned"] == "1"
    assert not p["EXEC"]
    legal = {int(v[0]): int(v[1]) for v in p["M"]}
    closer = {x for x in legal if legal[x] < int(d["before"])}
    assert len(legal) == len(p["M"]) == int(d["legal"]) and len(closer) == int(d["closer"])
    assert not any(int(v[2]) for v in p["M"] if int(v[0]) in closer)
    tactical = d["oep"] == "oep_explicit_wait"
    assert tactical == bool(p["E"]) and tactical == bool(p["G"])
    if tactical:
        (g,) = p["G"]
        assert g[0] == d["target"] and g[3:5] == o[8:10]
        weight = int(g[-1])
        n = int(g[3])
        menus = {}
        for phase in ("start", "finish"):
            menus[phase] = {}
            for stage, i, src, _, cnt, *_rest in p["U"]:
                if stage != phase:
                    continue
                if i == "0":
                    assert src == d["src"]
                seq = [v for v in p["A"] if v[:2] == [phase, i]]
                assert [int(v[2]) for v in seq] == list(range(int(cnt)))
                menus[phase][int(i)] = [list(map(int, v[3:6])) for v in seq]
            assert set(menus[phase]) == set(range(n))
        assert menus["finish"] == menus["start"]
        for e in p["E"]:
            genes = [list(map(int, v.split(","))) for v in e[14:]]
            assert sorted(v[0] for v in genes) == list(range(n))
            for i, s, _, kind, land, atk in genes:
                if e[0] != "spare":
                    assert [kind, land, atk] == menus["start"][i][s]
                if i == 0:
                    assert [s, kind, land, atk] == list(map(int, e[2:6]))
            score(*map(int, e[6:14]), weight)
        (win,) = [e for e in p["E"] if e[0] == "winner"]
        assert p["E"][-1] == win and win[3] == "0" and alone(win)
        assert [win[6], win[7], win[9]] == o[13:16] and o[11] == d["src"]
        assert not any(int(e[13]) > int(win[13]) for e in p["E"] if e[0] != "screen")
    assert bool(a) == bool(closer)
    if not a:
        return
    (case,) = a["CASE"]
    assert case[:6] == [
        int(reviews[c, k]["battle_round"]),
        int(d["seat"]),
        int(d["src"]),
        int(d["unit"]),
        int(d["target"]),
        1,
    ]
    assert case[9:] == [int(d["before"]), int(d["src_hp"]), int(b[3]), int(d["embarked"])]
    assert a["END"] == [
        [d["planner"], d["oep"], str(int(tactical)), d["guard"], d["legal"], d["closer"], "1"]
    ]
    live = {z[0]: z for z in a["LIVE"]}
    assert len(live) == len(a["LIVE"]) and {t: z[1] for t, z in live.items()} == legal
    assert all(z[2:4] == [0, 1] and z[7] == 1 for z in live.values())
    if not tactical:
        assert set(a) == {"CASE", "END", "LIVE"}
        assert p["SELECT"] == [[d["src"], d["src"], "-1", d["plan_kind"]]]
        (still,) = [int(v[3]) for v in p["STRAT"] if v[1] == d["src"]]
        moving = max(int(v[3]) for v in p["STRAT"] if int(v[1]) in closer)
        assert still > moving
        return ("strategic", still, moving, len(closer), len(live))
    assert not a.get("OUT")
    (base,) = a["W"]
    assert base == [int(win[j]) for j in [6, 7, 8, 9, 13]]
    originals = a["R"]
    extras = a.get("EX", [])
    assert [v[:4] for v in originals] == [[j, *order] for j, order in enumerate(menus["start"][0])]
    assert all(v[:2] == [-1, 2] and v[3] == -1 for v in extras)
    assert originals[0][1] == 0 and [originals[0][j] for j in [10, 11, 12, 15, 17]] == base
    moves = {}
    for v in originals + extras:
        idx, kind, loc, atk, project, blocked, final, hp, mp, sea, x, y, z, s2, s3, total, delta, rank = v
        score(x, y, z, total, s2, s3, delta, rank, weight)
        assert s2 and s3 and (project, blocked) in ((1, 0), (0, 1))
        if blocked:
            assert idx >= 0 and int(next(j for j in p["A"] if j[:3] == ["start", "0", str(idx)])[6])
            assert final == int(d["src"]) and loc not in live
        elif kind == 2:
            assert loc not in moves and loc in live and final == loc
            assert [hp, mp, sea] == live[loc][4:7]
            moves[loc] = v
    assert moves.keys() == legal.keys()
    offered = [v for v in originals if v[4] and v[2] in closer]
    assert offered
    best = max(offered, key=lambda v: v[-1])
    paths = []
    for v in offered:
        seen = [e for e in p["E"] if e[0] != "spare" and list(map(int, e[2:6])) == v[:4] and alone(e)]
        for e in seen:
            assert int(e[6]) == v[10]
            if e[0] != "screen":
                assert list(map(int, e[6:14])) == v[10:13] + v[15:16] + v[13:15] + v[16:]
        paths.append(
            (v[0], v[15], ("deep" if any(e[0] != "screen" for e in seen) else "first" if seen else "unseen"))
        )
    return ("oep", base[3], best[15], len(closer), len(live), best[-1] > base[-1], paths)


def reject(record, mutate):
    bad = deepcopy(record)
    mutate(bad)
    try:
        check(bad)
    except AssertionError:
        return
    raise AssertionError("undetected mutation")


def intact(rows, expected):
    data = b"".join(json.dumps(x, separators=(",", ":")).encode() + b"\n" for x in rows)
    assert hashlib.sha256(data).hexdigest() == expected


def endings():
    from forks226 import trials, dump

    records = read_rows("settle")
    assert [r["option"] for r in records] == list(trials()) and len(records) == 12
    idx = {}
    costs = []
    for r in records:
        c, t, k, cut, j, src, dest, attack, seat, target, uid, battle = r["option"]
        actions = r["actions"]
        a, b = r["reference"], r["alternative"]
        assert a[:4] == b[:4] == [c + 1, 2, 1, uid]
        assert a[4] == src and b[4] == dest
        assert all(1 < x[0] <= r["ticks"] and len(x) == 16 for x in actions)
        assert actions[0][:6] == [2, seat, uid, src, dest, 1]
        if attack >= 0:
            assert actions[1][:5] == [4, seat, uid, dest, attack] and actions[1][5] in (3, 10)
        assert all(1 < t <= r["ticks"] and 0 <= n <= 96 for t, _, n in r["cost"])
        costs.extend(n for _, _, n in r["cost"])
        assert len({z[0] for z in r["units"]}) == len(r["units"])
        (hit,) = [v for v in r["units"] if v[0] == uid]
        assert hit[1:] == [[src, seat, a[5]], [dest, seat, b[5]]]
        assert (uid, j) not in idx
        idx[uid, j] = r
    assert sum(len(r["actions"]) for r in records) == 1273 and sum(r["ticks"] for r in records) == 3442
    assert (len(costs), sum(costs), max(costs)) == (167, 14874, 96)
    assert all(r["reference"][7:10] == r["alternative"][7:10] for r in records if r["option"][10] != 146)

    def exchanges(pair):
        return [(x[2], x[7], x[9], x[10]) for x in idx[pair]["actions"] if x[5] in (3, 10)]

    assert exchanges((131, 5))[:2] == [(131, 161, 17, 24), (130, 161, 16, 13)]
    assert (161, 133, 6, 24) in exchanges((131, 5)) and (161, 133, 10, 29) in exchanges((131, 8))
    assert idx[131, 8]["alternative"][4:7] == [21557, 115, 3]
    sea = idx[146, 1]
    assert sea["reference"][9] == 7 and sea["alternative"][9] == 146
    assert (7, 118, 28, 13) in exchanges((146, 1))
    assert any(
        x["cycle"] == "2"
        and x["tick"] == "584"
        and [x["unit"], x["opp_id"], x["other_loss"]] == ["7", "231", "33"]
        for x in raw
    )
    assert idx[60, 4]["reference"][5] == 54 and idx[60, 4]["alternative"][5] == 80
    assert all(b != 60 for a, b, _, _ in exchanges((60, 4)))
    assert (116, 60, 0, 22) in exchanges((60, 3))
    assert (
        hashlib.sha256(b"".join(dump(r) + b"\n" for r in records)).hexdigest()
        == "b7cf405f254a6a076619ca7ae6a4b807ad931fdf5a074f3bc79bc69dc6a11954"
    )
    print("12 alternative openings / 1273 accepted commands / 167 further planning decisions (max 96)")


def main():
    endings()
    origins = read_rows("starts")
    sources(origins)
    intact(origins, "de24d111a659af31c9a4f662931c08b1771d2c94a8122cfe3e8108882cd13294")
    records = read_rows("waits")
    seal = "44fe4fd84dfc7ddc2f3d4fd823b40d069ab4bddc28b896dc1d48a9709e2f2b1c"
    intact(records, seal)
    assert (
        len(records) == len({r[2] for r in records}) == 17 and {tuple(r[0]) for r in records} == steps.keys()
    )
    tested = {tuple(r[0]): check(r) for r in records}
    cases = {k: v for k, v in tested.items() if v}
    assert sum(x[3] for x in cases.values()) == 18 and sum(x[4] for x in cases.values()) == 82
    assert sum(x[0] == "oep" for x in cases.values()) == 6
    assert sum(x[5] for x in cases.values() if x[0] == "oep") == 1
    assert cases[1, 340][1:3] == (-470, -449) and cases[1, 340][-1] == [
        (5, -449, "first"),
        (8, -455, "unseen"),
    ]
    assert cases[2, 464][1:3] == (22, -97) and cases[2, 464][-1] == [(1, -97, "deep")]
    assert cases[2, 473][1:3] == (40, 36)
    ctl = next(r for r in records if r[0] == [1, 340])
    for col in (0, 3, 4, 5, 6, 7, 10, 11, 12, 13, 14, 15, 16, 17):
        reject(ctl, lambda z: z[4]["R"][8].__setitem__(col, z[4]["R"][8][col] ^ (4 if col == 12 else 1)))
    for key, col in [
        ("CASE", 0),
        ("CASE", 2),
        ("CASE", 4),
        ("LIVE", 1),
        ("LIVE", 3),
        ("LIVE", 7),
        ("W", 4),
        ("EX", 0),
    ]:
        reject(ctl, lambda z: z[4][key][0].__setitem__(col, z[4][key][0][col] ^ 1))
    for tag, col in [("B", 10), ("O", 6), ("E", 13), ("M", 1)]:
        reject(ctl, lambda z: next(v for v in z[3] if v[0] == tag).__setitem__(col + 1, "-999"))
    # A rounded component can conceal a change of raw evidence.
    shifted = deepcopy(records)
    same = next(r for r in shifted if r[0] == [1, 340])
    assert same[4]["R"][8][12] == 31 and nd(0.45 * 30) == nd(0.45 * 31)
    same[4]["R"][8][12] = 30
    assert check(same) == cases[1, 340]
    try:
        intact(shifted, seal)
    except AssertionError:
        pass
    else:
        raise AssertionError("unchanged totals masked a component change")
    for key, result in cases.items():
        print(key, result)
    print("15 prefixes / 177 ticks / 17 waits / 7 cuts / 26 semantic mutations + 1 rounded mutation rejected")


if __name__ == "__main__":
    main()
