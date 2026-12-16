"""Verify the untrimmed G/U comparison and replay the narrow counters from prior receipts.
Pass an optional path to the original committed evidence directory.
"""

from collections import Counter, defaultdict
from pathlib import Path
import sys
import json
import hashlib

local = Path(__file__).resolve().parent
folder = Path(sys.argv[1] if len(sys.argv) > 1 else local).resolve()
sys.path[:0] = [str(folder), str(folder.parents[1] / "tools")]
if not __debug__:
    raise RuntimeError("checks required")
from late203 import questions, read

DIGEST = "c181366719d54acee00de3e993225a5ac7f2efab2a5a39136a1589e0ca61be36"


def full():
    data = (local / "original221.jsonl").read_bytes().replace(b"\r\n", b"\n")
    assert hashlib.sha256(data).hexdigest() == DIGEST
    pairs = list(map(json.loads, data.splitlines()))
    assert [p["index"] for p in pairs] == list(range(11))
    sources = (folder / "portfolio84-inputs.tsv").read_text("utf8").splitlines()[1:]
    assert len(pairs) == len({x["input"] for x in pairs})
    assert {x["input"] for x in pairs} == {s.split("\t")[-1] for s in sources}
    outcomes = {
        p["index"]: p["after"]
        for p in map(json.loads, (folder / "decisions218.jsonl").read_text("utf8").splitlines())
        if p["group"] == "roots"
    }
    assert len(outcomes) == 11
    sums = Counter()
    for i, t in enumerate(pairs):
        assert t["matched"][0] == t["matched"][1]
        sums.update([f"v{t['version']}"])
        a, b = t["arms"]
        winners = []
        for mode, arm in enumerate([a, b]):
            paid, screen, deep, final, cnt, w = arm["account"]
            trace = arm["trace"]
            roster = arm["roots"]
            assert screen == len(roster) == 12 + mode and paid == screen + deep + final <= 96
            assert len({r[-1] for r in roster}) == len(roster)
            assert [p[0] for p in roster] == list(range(len(roster)))
            costs = Counter()
            panels = defaultdict(list)
            cursor = 0
            for ph, id_, draw, before, r, cap, _, _, ok, alias, _ in trace:
                assert 0 <= id_ < len(roster) and before == cursor <= r <= cap <= 96
                if alias >= 0:
                    assert before == r
                costs[id_] += r - before
                cursor = r
                if ph:
                    panels[ph, draw].append((id_, ok))
            assert cursor == paid
            assert sum(r - before for ph, _, _, before, r, *_ in trace if ph == 3) == deep
            assert sum(r - before for ph, _, _, before, r, *_ in trace if ph == 4) == final
            assert len(arm["panels"]) == len(panels)
            for ph, draw, n, ok in arm["panels"]:
                batch = panels.pop((ph, draw))
                assert len({s for s, _ in batch}) == len(batch) <= n
                assert ok == int(len(batch) == n and all(v for _, v in batch))
            assert not panels
            assert sum(ok for ph, _, _, ok in arm["panels"] if ph == 4) == cnt
            assert all(o[4] == costs[o[0]] and o[2] for o in roster)
            assert sum(o[7] == 3 for o in roster) == w
            (winner,) = [o for o in roster if o[-2]]
            winners.append(winner[-1])
            sums.update({f"draws_{mode}": cnt, f"paid_{mode}": paid})
        assert winners[0] == winners[1] == t["command"][-1]
        ref = outcomes[i]
        assert [ref[j] for j in ("paid", "screen", "deep", "draws", "finals")] == [
            b["account"][j] for j in (0, 1, 2, 4, 5)
        ]
        assert [e[:9] for e in ref["events"]] == [
            [ph, j, d, r - before, reused, v, ok, alias, hits]
            for ph, j, d, before, r, cap, reused, v, ok, alias, hits in b["trace"]
        ]
        assert ref["panels"] == b["panels"]
        for root, pub in zip(b["roots"], ref["candidates"], strict=True):
            assert [root[j] for j in (0, 4, 5, 7, 6, 13, 14)] == pub[:1] + pub[2:]
        (u,) = [o for o in b["roots"] if o[3]]
        sums.update(u_deep=u[7] >= 2, u_final=u[7] == 3)
        for x, y in zip(a["roots"], [o for o in b["roots"] if not o[3]], strict=True):
            assert x[-1] == y[-1] and x[2:4] == y[2:4] == [1, 0] and x[6:8] == y[6:8] and x[9] == y[9]
            sums.update(
                ordinary=1,
                final=x[7] == 3,
                deep=x[7] >= 2,
                fewer=y[5] < x[5],
                more=y[5] > x[5],
                score=x[13] != y[13],
            )
        assert t["finish"][5:7] == [str(len(t["moves"])), "0"] and t["finish"][-1] == t["settled"][-1]
        for issued, m in zip(t["issued"], t["moves"], strict=True):
            assert issued[0] < m[0] and issued[1:] == m[1:5] and m[5]
            sums.update(settled=1, attacks=m[1] == 3, mine=m[13], peer=m[14])
        for reserve in t["reserves"]:
            assert reserve[11] == "1" and reserve[12] == "1" and reserve[1] == reserve[18]
            assert any(r[1:4] == reserve[18:21] for r in t["orders"])
        sums.update(reserves=len(t["reserves"]), directives=len(t["orders"]), random=t["random_steps"])
    assert [
        sums[k] for k in ("ordinary", "final", "deep", "fewer", "more", "draws_0", "draws_1", "settled")
    ] == [132, 25, 64, 4, 0, 59, 57, 282]
    print("full", dict(sums))


def narrow():
    archive, truth, tracks, closed, tasks = questions(folder, folder)
    obs = {tuple(key): (n, p, t, r) for key, n, p, t, r in read(folder, "visits204")}
    states = {x.idx: x for x in archive.both}

    def get(idx):
        x = states[idx]
        if idx in tracks:
            _, q, series = tracks[idx]
            path = [r for _, r in series]
            n, pending, last, table = obs.get(idx, (len(x.path), 0, path[-1], q["offers"]))
            assert n == len(x.path) and last[:5] == path[-1][:5]
            path[-1] = last
            (winner,) = [i for i, *_, w in table if w]
            market = {i: [p, u, h, g] for i, p, u, h, g, w in table}
        else:
            path = x.path
            market = x.market
            winner = x.winner
            pending = 0
        assert len(path) >= len(x.path)
        return x, winner, market, path, pending

    data = {i: get(i) for i in states}
    stats = Counter()
    losses = {}
    for j, m, t in data:
        if t != 10:
            continue
        x, a, u, p, px = data[j, m, 10]
        y, b, v, q, py = data[j, m, 11]
        assert list(u) == [i for i in v if i != 8] and len(p) >= len(x.path) and len(q) >= len(y.path)
        n = Counter()
        for i in u:
            s, t0 = x.market[i][1], y.market[i][1]
            r, t1 = u[i][1], v[i][1]
            assert r >= s and t1 >= t0
            previous_loss = max(0, s - t0)
            w = max(0, r - t1)
            n.update(
                old=previous_loss,
                new=w,
                survive=min(previous_loss, w),
                added=max(0, w - previous_loss),
                removed=max(0, previous_loss - w),
                net=w - previous_loss,
                old_items=previous_loss > 0,
                new_items=w > 0,
                old_only=previous_loss > 0 == w,
                new_only=w > 0 == previous_loss,
                gainleft=r - s,
                gainright=t1 - t0,
                first=t0 == 0 and s > 0,
            )
            A = [z[1] for z in p if z[0] == i and z[6]]
            B = [z[1] for z in q if z[0] == i and z[6]]
            assert len(A) == r and len(B) == t1, (j, m, i, r, len(A), t1, len(B))
            pos = next((k for k, (a0, b0) in enumerate(zip(A, B)) if a0 != b0), min(r, t1))
            n.update(
                lcount=r,
                rcount=t1,
                equal=A == B,
                prefix=pos,
                diverged=pos < min(r, t1),
                exposure=min(r, t1) - pos,
                gained=max(0, t1 - r),
                displaced=w > 0 and pos < min(r, t1),
            )
        n.update(
            gainU=v[8][1] - y.market[8][1],
            utotal=v[8][1],
            umoney=v[8][0],
            ou=y.winner == 8,
            u=b == 8,
            other=b != 8 and b != a,
            groups=n["new"] > 0,
            strict=n["new"] > n["old"],
            recover=n["new"] < n["old"],
            pending10=bool(px),
            pending11=bool(py),
        )
        losses[j, m] = n
        stats.update(n)
    first = Counter()
    bycase = {}
    diff = []
    for (j, m), n in losses.items():
        a, b = [data[j, m, x][3] for x in (10, 11)]
        d = Counter(z[1] for z in b)
        for i in data[j, m, 10][2]:
            L = [z[1] for z in a if z[0] == i and z[6]]
            R = [z[1] for z in b if z[0] == i and z[6]]
            if not L or not R:
                first["empty", bool(L), bool(R)] += 1
            elif L[0] != R[0]:
                first["nomatch"] += 1
                diff.append((j, m, i, L, R))
            if len(L) == len(R) and L != R:
                first["equal_visit_shift"] += 1
                bycase.setdefault((j, m), (i, L, R))
        first.update(dupes=sum(s - 1 for s in d.values()), twice=sum(s > 1 for s in d.values()), n=1)
        if n["other"]:
            first.update(
                dif=1,
                split=bool(n["diverged"]),
                winner_loss=bool(n["new"]),
                extra=bool(n["gainleft"] or n["gainright"]),
                only=not n["new"],
            )

    assert len(losses) == 132
    assert [stats[k] for k in ("old", "survive", "added", "removed", "new", "old_only", "new_only")] == [
        239,
        218,
        46,
        21,
        264,
        21,
        17,
    ]
    assert [stats[k] for k in ("old_items", "new_items", "gained", "gainleft", "gainright", "gainU")] == [
        163,
        159,
        12,
        62,
        38,
        20,
    ]
    assert (
        first["empty", False, False] == 172
        and not first["empty", True, False]
        and not first["empty", False, True]
    )
    assert first["equal_visit_shift"] == 50 and not diff
    print("narrow", dict(stats), dict(first))


if __name__ == "__main__":
    full()
    narrow()
