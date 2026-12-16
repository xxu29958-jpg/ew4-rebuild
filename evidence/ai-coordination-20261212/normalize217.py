"""Condense local pre-recorded audits, order swaps and full permutation runs.

    python normalize217.py <capture214> <verified215> <observer217> <new-dir>
All inputs are local. No launches, imports of game code, or save exports.
"""

from pathlib import Path
import sys
import json
import collections
from collections import Counter, defaultdict
from itertools import permutations
import struct

if not __debug__:
    raise RuntimeError("assertions required")
q, b, place, dest = map(Path, sys.argv[1:5])


def rows(tag, stem="audit"):
    raw = b / f"{stem}-{tag}-focus.raw"
    groups = {}
    for line in raw.read_text("utf8").splitlines():
        t, *r = line.split("\t")
        if t == "BEG":
            k = r[0]
            groups[k] = []
        else:
            groups[k].append(line)
    return groups


def part(L, name):
    return [s.split("\t")[1:] for s in L if s.startswith(name + "\t")]


def parse(L):
    (t,) = part(L, "T")
    c = [x.split(",") for x in t[12:]]
    return t, c, next(r[0] for r in c if r[-1] == "1")


def one(tag, k, first, last):
    return (place / "sample" / f"{tag}-{k}-{first}-{last}.raw").read_text("utf8").splitlines()


def derive(k, n, switched, policy):
    original = "123456789"[:n]
    swap = original[switched - 1] + original[1 : switched - 1] + "1" + original[switched:]
    order = ["".join(p) for p in permutations(original)]
    path = place / policy
    file = path / f"play-{k}-{n}.raw"
    existing = {}
    if policy == "common":
        for s, v in ((1, original), (switched, swap)):
            existing[v] = (place / "route" / f"play-{k}-1-{s}.raw").read_text("utf8").splitlines()[1:]
    else:
        existing[original] = json.loads((q / "play.json").read_bytes())[str(k)]
    for line in file.read_text("utf8").splitlines():
        if line.startswith("BEG\t"):
            key = line.split("\t")[1]
            assert key not in existing
            existing[key] = []
        else:
            existing[key].append(line)
    assert set(order) == set(existing)
    return existing


def chain(L):
    changes = {}
    logs = []
    for s in L:
        action, *r = s.split("\t")
        if action in ("PUT", "HIT", "SKIP"):
            logs.append((action, *r[1:]))
        if action == "END":
            stage, i, d, a, b = map(int, r)
            changes[stage, i, d] = (b - a, logs)
            logs = []
    assert not logs
    return changes


def scan(base):
    events = chain(base)
    seen = set()
    extra = {}
    shape = defaultdict(set)
    for (stage, i, d), (fee, logs) in events.items():
        for row in logs:
            if len(row) != 2:
                continue
            event, key = row
            if stage != 4 or not d:
                seen.add(key)
                continue
            if key in seen:
                continue
            if key not in extra:
                assert event == "PUT"
                extra[key] = len(extra)
            shape[d].add(extra[key])
    return extra, {k: sorted(v) for k, v in shape.items()}


def terms(record):
    values = {}
    for i, w, c, b, m in part(record, "V"):
        value = [struct.unpack("<d", int(w).to_bytes(8, "little"))[0], int(c), int(b), int(m)]
        assert i not in values or values[i] == value
        values[i] = value
    return values


def export(k, n, swapped):
    first = "123456789"[:n]
    data = derive(k, n, swapped, "common")
    old = derive(k, n, swapped, "independent")
    base = data[first]
    facts, shape = scan(base)
    t, _, _ = parse(base)
    binding = {v[1]: v[2:5] for v in part(base, "C")}
    meta = terms(base)
    cands = [v[1] for v in part(base, "E") if v[0] == "4" and v[2] == "0"]
    assert cands
    raw = defaultdict(dict)
    for v in part(base, "E"):
        if v[0] == "4":
            raw[int(v[2])][v[1]] = int(v[7])
    trial = [v for v in part(base, "E") if v[0] == "4" and v[2] != "0"]
    cap = int(trial[0][5])
    credit = cap - int(trial[0][3])
    gate = 9 * len(cands) + cap - int(part(base, "E")[0][5])
    costs = {}
    views = {}
    for mode, results in [("common", data), ("independent", old)]:
        counts = Counter()
        seals = defaultdict(set)
        prices = {}
        for perm, L in results.items():
            ref, c, w = parse(L)
            assert t[:6] == ref[:6] and t[7:9] == ref[7:9] and t[11] == ref[11]
            voted = int(ref[10])
            sequence = list(map(int, ("0" + perm)[:voted]))
            E = part(L, "E")
            assert [r for r in E if r[0] != "4" or r[2] == "0"] == [
                r for r in part(base, "E") if r[0] != "4" or r[2] == "0"
            ]
            assert all(x[3] == "1" for x in part(L, "P"))
            assert len([v for v in E if v[0] == "4"]) == voted * len(cands)
            projs = part(L, "C")
            if projs:
                assert terms(L) == meta
                assert binding.keys() == {v[1] for v in projs}
            evt = chain(L)
            known = set()
            for pos, d in enumerate(sequence):
                vote = [r for r in E if r[0] == "4" and int(r[2]) == pos]
                assert [r[1] for r in vote] == cands
                assert {r[1]: int(r[7]) for r in vote} == raw[d]
                if not d:
                    continue
                billed = sum(int(r[4]) - int(r[3]) for r in vote)
                required = set(shape.get(d, []))
                once = required - known
                if evt:
                    ask = []
                    learned = []
                    for idx in cands:
                        for row in evt[4, int(idx), pos][1]:
                            if len(row) > 1 and row[1] in facts:
                                ask.append(facts[row[1]])
                                if row[0] == "PUT":
                                    learned.append(facts[row[1]])
                    assert set(ask) == required and sorted(learned) == sorted(once)
                known |= required
                prices.setdefault(d, billed - len(once))
                assert prices[d] == billed - len(once)
            byid = {v[0]: int(v[6]) for v in c}
            if projs:
                for j, i, rank, s, score, label, *response in projs:
                    if i not in cands:
                        continue
                    assert j == i and binding[i][:2] == [rank, s] and int(score) == byid[i]
                    bound = sequence[0 if label == "nominal_map" else int(label.split("_")[-1])]
                    assert bound == min(sequence, key=lambda d: raw[d][i])
                    seals[i, bound].add(tuple(response))
            worst = min(sequence, key=lambda d: raw[d][w])
            counts[int(ref[6]), tuple(sorted(sequence[1:])), tuple(byid[i] for i in cands), w, worst] += 1
        assert all(len(v) == 1 for v in seals.values())
        costs[mode] = [prices[i] for i in range(1, n + 1)]
        views[mode] = dict(
            rows=[
                [paid, list(active), list(scores), int(w), bound, z]
                for (paid, active, scores, w, bound), z in sorted(counts.items())
            ],
            binding=[(int(i), d, *v) for (i, d), values in sorted(seals.items()) for v in values],
            binding_records=len(results) - int(mode == "independent"),
        )
    return dict(
        index=k,
        gate=gate,
        limit=cap,
        credit=credit,
        once=[shape.get(t, []) for t in range(1, n + 1)],
        facts=[[int(x) for x in key.split("|")[0].split(",")] + [int(key.split("|")[1])] for key in facts],
        proposals=[
            dict(
                id=int(i),
                rank=int(binding[i][0]),
                adjustment=meta[i],
                payoff=[raw[d][i] for d in range(n + 1)],
            )
            for i in cands
        ],
        private=costs,
        observations=views,
    )


t = Counter()
comparisons = []
checks = 0
for tag in ("play", "roots", "historical"):
    for k, L in rows(tag, "verified").items():
        c, cv, w = parse(L)
        e = [list(map(int, r)) for r in part(L, "E")]
        p = [list(map(int, r)) for r in part(L, "P")]
        upgrade = sum(x[0] == 3 and x[3] for x in p)
        n = int(c[10]) - upgrade
        t["inputs"] += 1
        t["optional"] += n
        t["no_optional"] += n == 0
        fees = [r for r in e if r[0] == 4]
        if n:
            extra = [r for r in fees if r[2] >= upgrade]
            limit = fees[0][5]
            budget = e[0][5]
            width = int(c[11]) - sum(z[6] == 4 and z[2] == upgrade for z in extra)
            before = extra[0][3]
            rem = limit - extra[-1][4]
            gate = limit - budget + 9 * width

            chunks = collections.defaultdict(list)
            for line in L:
                head, *buf = line.split("\t")
                if head == "AUDIT":
                    checks += 1
                if head == "USED":
                    if int(buf[0]) == 4 and int(buf[2]) >= upgrade and int(buf[2]) < upgrade + n:
                        chunks[int(buf[2])].append(checks)
                    checks = 0
            ck = [sum(r[4] - r[3] for r in extra if r[2] == v) for v in chunks]
            old = [z + sum(chunks[v]) for z, v in zip(ck, chunks)]
            varies = len(set(ck)) > 1
            unstable = len(set(old)) > 1
            t["new_var"] += varies
            t["old_var"] += unstable
            close = sum(1 for z in ck if z + limit - before - sum(ck) >= gate)
            if close < len(ck):
                t["restricted"] += 1

            if not (varies or unstable or (tag == "historical" and k in ("248", "420"))):
                continue
            ref = ck if varies else old
            if varies or unstable:
                low, high = min(ref), max(ref)
                i = ref.index(low)
                j = ref.index(high)
            else:
                i, j = 0, len(ref) - 1
            a1, b1 = sorted([i + upgrade, j + upgrade])
            result = one(tag, k, a1, b1)
            baseline = parse(L)
            after = parse(result)
            base, c0, win = baseline
            fresh, c1, now = after
            assert base[:6] == fresh[:6] and base[7:9] == fresh[7:9] and base[11] == fresh[11]
            assert [r[:2] for r in c0] == [r[:2] for r in c1]
            new = [list(map(int, row)) for row in part(result, "E")]

            def ready(x):
                return x[0] != 4 or x[2] < upgrade

            assert [r for r in new if ready(r)] == [r for r in e if ready(r)]
            by = {(v[2], v[1]): v for v in extra}
            feesdiff = []
            values = []
            old_cont = []
            freshcost = []
            okmap = {a1: b1, b1: a1}
            for rn in range(upgrade, int(fresh[10])):
                draw = okmap.get(rn, rn)
                newer = [v for v in new if v[0] == 4 and v[2] == rn]
                freshcost.append(sum(v[4] - v[3] for v in newer))
                for v in newer:
                    if (draw, v[1]) not in by:
                        continue
                    w = by[draw, v[1]]
                    if not w[8] or not v[8]:
                        continue
                    if v[7] != w[7]:
                        values.append((rn, v[1], w[7], v[7]))
                    if v[4] - v[3] != w[4] - w[3]:
                        feesdiff.append((rn, v[1], w[4] - w[3], v[4] - v[3]))
                    if v[10] != w[10]:
                        old_cont.append((rn, w[10], v[10]))
            t["tested"] += 1
            t["fee_change"] += int(bool(feesdiff))
            t["outcome"] += int(bool(values))
            t["weight"] += int(bool(old_cont))
            t["choice"] += win != now
            t["count_change"] += base[10] != fresh[10]

            assert not values and not old_cont and base[10] == str(n + upgrade)
            if feesdiff:
                # Ensure each exchanged price moves with a prior empty query.
                def trace(a0, b0, ref):
                    raw = (place / "route" / f"{tag}-{k}-{a0}-{b0}.raw").read_text("utf8").splitlines()
                    assert all(part(raw, r) == part(ref, r) for r in ("P", "T", "E"))
                    return chain(raw)

                original = trace(a1, a1, L)
                reverse = trace(a1, b1, result)
                for rn, i, u, v in feesdiff:
                    old_log = original[4, i, okmap.get(rn, rn)]
                    new_log = reverse[4, i, rn]
                    assert (u, v) == (old_log[0], new_log[0])
                    assert u - v == new_log[1].count(("SKIP",)) - old_log[1].count(("SKIP",))
            rec = dict(
                tag=tag,
                index=int(k),
                info=base[1],
                seat=int(base[2]),
                before=before,
                limit=limit,
                gate=gate,
                exchange=[a1, b1],
                original=ck,
                reversed=freshcost,
                paid=[int(base[6]), int(fresh[6])],
                winner=[int(win), int(now)],
                prices_changed=feesdiff,
            )
            if base[10] != fresh[10]:
                assert all(x[3] for x in p + [[int(y) for y in z] for z in part(result, "P")])
                rec["payoff"] = [[x[1], x[2], x[7]] for x in fees]
                rec["reverse_payoff"] = [[x[1], x[2], x[7]] for x in new if x[0] == 4]
            comparisons.append(rec)

records = [export(k, n, r) for k, n, r in [(29, 4, 2), (2412, 6, 4)]]
dest.mkdir()
for name, v in [("native217", records), ("exchanges217", dict(summary=dict(t), comparisons=comparisons))]:
    with (dest / (name + ".json")).open("x", encoding="utf8", newline="\n") as f:
        f.write(json.dumps(v, indent=2) + "\n")
print(dict(t))
