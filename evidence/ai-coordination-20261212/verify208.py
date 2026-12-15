"""Cross-check frozen decisions, released inputs, missing responses and real handoffs."""
import csv
import hashlib
import json
from collections import Counter, defaultdict
from pathlib import Path
import re
import sys

if not __debug__:
    raise RuntimeError("Assertions required")
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from tails189 import score

DIGESTS = dict(
    rng="b1d92f6b6ea820c54b9f541fa8e8ecb991780001af99f7492ef08e51e0ec20db",
    roots="519ce8902c89196f55b785272e55b5c14150b2356cd3930f7d1f1d576d46945e",
    history="648ca61e1460124f324c24f70f9ffad82563d03bbd2d0ce344c3b2df8a60a25e",
    tails="29e9a19367ea4b6db987c46354cdc769a7317754e02b47c09270578163d27ccd",
    orders="27d33adaddbbeb215b15723023f4441bd094a72989188a3bcd92f42f0158d612",
)


def packet(name):
    content = (HERE / (name+"208.json")).read_bytes().replace(b"\r\n", b"\n")
    assert hashlib.sha256(content).hexdigest() == DIGESTS[name]
    return json.loads(content)


def table(name):
    with (HERE / ("release206-"+name+".tsv")).open(encoding="utf8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t", strict=True))


def index(row):
    return (int(row["cycle"])-1)*2000 + int(row["tick"])


def win(g):
    w, = [v[0] for v in g["R"] if v[14]]
    return w


def identity(g):
    return [(c[:4], c[9], c[15]) for c in g["R"]]


def visits(g):
    return zip([x for x in g["E"] if x[0] == 2], g["V"], strict=True)


def observed(g):
    result = {}
    for stage, draw, size, done in g["P"]:
        if not done:
            continue
        panel = [e for e in g["E"] if e[0] == stage and e[2] == draw]
        assert len(panel) == size and all(e[8] for e in panel)
        for item in panel:
            key = tuple(item[:3])
            assert key not in result
            result[key] = item[7]
    return result


def inspect(g):
    n, initial, contenders, final, draws, count = g["cost"]
    assert 0 < n == initial + contenders + final <= 96
    assert re.fullmatch(r"[0-9a-f]{64}", g["input"])
    roots = g["R"]
    assert len(roots) >= initial == sum(c[2] for c in roots)
    assert sum(c[4] for c in roots) == n
    assert roots[win(g)][2] == 1
    assert all(c[0] == i and not c[3] for i, c in enumerate(roots))
    cursor = 0
    paid = Counter()
    for phase, i, draw, before, after, limit, reuse, value, ok, link, hits in g["E"]:
        assert cursor == before <= after <= limit <= 96 and roots[i][2] == 1 and hits >= 0
        if link != -1:
            assert i != link and before == after and phase in (3, 4)
        if phase == 0:
            assert before + 1 == after and ok
        paid[i] += after - before
        cursor = after
    assert cursor == n and all(c[4] == paid[c[0]] for c in roots)
    if g["V"]:
        assert g["method"] == "ismcts_ucb" and not g["P"] and draws == 0
        accepted = Counter()
        for index_in_tree, (event, path) in enumerate(visits(g)):
            phase, i, draw, before, after, limit, reuse, value, ok, link, hits = event
            assert [i, draw] == path[:2] and draw == index_in_tree
            assert before + 1 + sum(path[4:7]) == after and not path[13] and not path[14]
            accepted[i] += ok
        assert all(c[5] == accepted[c[0]] for c in roots)
    else:
        assert g["method"] == "staged_shared_panel_ply4"
        assert draws == sum(int(stage == 4 and done) for stage, _, _, done in g["P"])
        assert all(size == count for stage, _, size, done in g["P"] if stage == 4 and done)


def sources():
    roots = {}
    for mask, records in packet("roots").items():
        resolved = roots[int(mask)] = {}
        for key, item in records.items():
            k = int(key)
            if isinstance(item, int):
                item = roots[item][k]
            else:
                inspect(item)
            resolved[k] = item
    reviews = {index(x): x for x in table("reviews")}
    options = defaultdict(list)
    for option in table("options"):
        options[index(option)].append(option)
    base = roots[0]
    assert len(base) == 64 and base.keys() == reviews.keys() == roots[31].keys()
    assert len({g["input"] for g in base.values()}) == 64
    for j, g in base.items():
        s = reviews[j]
        assert [s[f] for f in ("seat", "battle_round", "info", "winner", "nodes")] == list(
            map(str, [g["seat"], g["round"], g["info"], win(g), g["cost"][0]]))
        for c, row in zip(g["R"], options[j], strict=True):
            assert list(map(str, c[:15])) == list(row.values())[3:]
    for group in roots.values():
        for j, g in group.items():
            assert identity(g) == identity(base[j])
            for field in ("input", "seat", "round", "info", "country", "method"):
                assert g[field] == base[j][field]
    return roots, reviews


def compare(before, after):
    changes = {}
    counts = Counter()
    for j, x in before.items():
        y = after[j]
        if win(x) != win(y):
            changes[j] = win(x), win(y)
        assert [(v[1], v[7]) for v in x["E"] if v[0] == 0] == [
            (v[1], v[7]) for v in y["E"] if v[0] == 0]
        for a, b in zip(x["R"], y["R"], strict=True):
            assert b[5] >= a[5] and b[6] >= a[6]
            counts["offers"] += 1
            counts["legal"] += a[2]
        if x["V"]:
            counts["trees"] += 1
            a, b = list(visits(x)), list(visits(y))
            assert len(a) <= len(b)
            for n, ((left, lv), (right, rv)) in enumerate(zip(a, b)):
                assert left[:3] == right[:3] and lv[:2] == rv[:2] and lv[2] <= rv[2]
                if left[7:9] != right[7:9] or lv[2:4]+lv[7:13] != rv[2:4]+rv[7:13]:
                    assert n + 1 == len(a) and left[4] == 96
                    counts["finish"] += 1
                    counts["changed_return"] += left[7] != right[7]
                    counts["restored"] += not left[8]
        else:
            counts["panels"] += 1
            assert observed(x).items() <= observed(y).items()
            assert [p[:3] for p in x["P"] if p[3]] == [p[:3] for p in y["P"] if p[3]][:sum(p[3] for p in x["P"])]
        for tag, g in (("before", x), ("after", y)):
            counts[tag, "nodes"] += g["cost"][0]
            counts[tag, "rounds"] += g["cost"][4]
            counts[tag, "pairs"] += len(observed(g))
            counts[tag, "visits"] += len(g["V"])
            counts[tag, "counted"] += sum(e[8] for e, v in visits(g))
    return changes, counts


def history(base):
    past = packet("history")
    older = past["olderInputs"]
    assert set(older) == {"117", "205", "374"}
    for key, other in older.items():
        current = base[int(key)]
        assert other["input"] != current["input"] and other | {"input": current["input"]} == current
    stages = {}
    for sha, samples in past["commits"].items():
        code = sha[:7]
        assert code not in stages and re.fullmatch(r"[a-f0-9]{40}", sha)
        stages[code] = {}
        for key, g in samples.items():
            inspect(g)
            same = base[int(key)]
            assert all(g[name] == same[name] for name in ("input", "seat", "info", "country", "method"))
            assert [r[:4]+r[-1:] for r in g["R"]] == [r[:4]+r[-1:] for r in same["R"]]
            stages[code][int(key)] = win(g)
    assert stages == {
        "a08e08e": {1: 0, 2: 6, 117: 2, 205: 7, 374: 2},
        "0e8d2d3": {1: 1, 2: 6, 117: 4, 205: 0, 374: 2},
        "32869b9": {2: 6, 117: 4, 205: 0}, "1957be7": {2: 6, 117: 4, 205: 0},
        "3d1c10a": {117: 4, 205: 0, 374: 2}, "3905822": {117: 4, 205: 0, 374: 2},
        "370c06a": {117: 2, 205: 0, 374: 0}, "88d7192": {117: 2, 205: 0, 374: 0}}


def answers(roots, jobs):
    truth, missing = {}, set()
    for mask, group in roots.items():
        for j, g in group.items():
            path = defaultdict(list)
            for e, v in visits(g):
                i, t = v[:2]
                path[i].append(t)
                key = j, i, tuple(path[i])
                if e[4] < e[5] and not v[3]:
                    assert e[8]
                    value = [e[7], *v[2:4], *v[7:13]]
                    assert truth.setdefault(key, value) == value
                elif mask in (0, 31):
                    missing.add(key)
    assert len(truth) == 947 and len(missing) == 31
    absent = sorted(missing - truth.keys())
    assert len(absent) == 18
    costs = []
    for key, (j, i, draws, (base, fee, cost), seq) in zip(absent, jobs, strict=True):
        assert (j, i, tuple(draws)) == key
        c = roots[0][j]["R"][i]
        assert (c[9], c[12]) == (base, fee)
        cursor = 1
        for index, (draw, event) in enumerate(zip(draws, seq, strict=True)):
            t, begin, end, x, done, depth, cut, a, b, d, p, q, s, h, k, l, cut3, cut4, head = event
            assert draw == t and cursor == begin < end <= cost < 96
            assert end-begin == 1+a+b+d and done and not (cut or cut3 or cut4)
            assert x <= head
            cursor = end
            prefix = j, i, tuple(draws[:index+1])
            value = [x, depth, cut, p, q, s, h, k, l]
            assert truth.setdefault(prefix, value) == value
        assert cursor == cost
        costs.append(cost)
    assert (sum(costs), max(costs)) == (1065, 91)
    return truth


def compensate(j, g, truth, params):
    # Replace exactly the last draw under its own history. No selection or
    # outside evidence is fed back to an earlier or a different draw.
    path, samples = defaultdict(list), defaultdict(list)
    weights = params[str(j)]
    assert sorted(s[0] for s in weights.values()) == list(range(len(weights)))
    for e, v in visits(g):
        i, t = v[:2]
        path[i].append(t)
        prev = [e[7], *v[2:4], *v[7:13]]
        full = truth[j, i, tuple(path[i])]
        if t != len(g["V"]) - 1:
            assert prev == full and e[8]
        if e[8]:
            samples[i].append(e[7])

    def value(k, fx):
        _, w, bonus = weights[str(k)]
        return score(fx, w, g["R"][k][12], bonus)

    def best(costs):
        return max(costs, key=lambda k: (costs[k], g["R"][k][9], -weights[str(k)][0]))

    actual = {k: value(k, ys) for k, ys in samples.items()}
    assert all(x == g["R"][k][13] for k, x in actual.items()) and best(actual) == win(g)
    replace = (samples[i][:-1] if e[8] else samples[i][:]) + full[:1]
    other = actual | {i: value(i, replace)}
    return (prev != full, prev[0] != full[0], actual.get(i) != other[i], best(actual) != best(other))


def completeness(roots):
    data = packet("tails")
    truth = answers(roots, data["jobs"])
    diffs = {}
    for mode, expected in ((31, [18, 13, 9, 1]), (0, [11, 7, 5, 0])):
        rows = {j: compensate(j, g, truth, data["params"]) for j, g in roots[mode].items() if g["V"]}
        diffs[mode] = rows
        assert [sum(col) for col in zip(*rows.values())] == expected
        assert [j for j, x in rows.items() if x[3]] == ([374] if mode == 31 else [])
    assert [j for j, g in roots[31].items() if any(not e[8] for e, v in visits(g))] == [262]
    assert roots[31][374]["E"][-1][7] == 283 and roots[0][374]["E"][-3][7] == 254
    assert roots[31][374]["R"][2][13] == 251 and roots[0][374]["R"][2][13] == 248
    assert win(roots[6][374]) == 2 and win(roots[2][374]) == win(roots[4][374]) == 0
    assert [win(roots[m][117]) for m in (6, 2, 4, 0)] == [4, 2, 1, 1]
    for m, rounds, w in ((3, 2, 5), (1, 3, 6), (2, 3, 6), (0, 5, 5)):
        g = roots[m][2060]
        assert (g["cost"][4], win(g)) == (rounds, w)
        vals = observed(g)
        for k, series in ((5, [588, 590, 588, 585, 574]), (6, [588, 591, 589, 586, 574])):
            assert [vals[4, k, t] for t in range(rounds)] == series[:rounds]
    x = roots[0][2060]["R"]
    assert x[5][9:14] == x[6][9:14] == [601, 585, 576, 0, 590] and x[5][15] != x[6][15]
    print("18 extra queries, 1065 separately charged nodes, one original winner sensitive, none in release")


def follow(roots, reviews):
    steps = table("steps")
    stamp = packet("rng")
    raw = {index(s): s for s in steps}
    real = defaultdict(list)
    for s in steps:
        if s["accepted"] == "1":
            real[int(s["cycle"])].append(s)
    tail = {}
    for j, a in reviews.items():
        end = int(a["advance"]) + (j//2000)*2000
        assert stamp[str(j)][0] == raw[end]["rng"]
        tail[j//2000+1] = stamp[str(j)][1]
    pack = packet("orders")
    results = {}
    different, rng_diff, equal, claims = [], [], [], {}
    count = reserves = 0
    for key, record in pack["moves"].items():
        j, mode = map(int, key.split("_"))
        g = roots[mode][j]
        seat = g["seat"]
        start, = record["I"]
        assert start[:4] == [0, 29, seat, g["round"]] and start[7:] == [g["input"], g["country"]]
        n, = record["N"]
        assert n[1:6] == [seat, g["round"], g["info"], g["cost"][0], win(g)]
        for q, c in zip(record["Q"], g["R"], strict=True):
            assert q[1:] == [c[i] for i in (0, 2, 9, 4, 5, 6, 13, 14)]
        assigned = record.get("R", [])
        assert len(set(v[2] for v in assigned)) == len(assigned)
        assert all(r[1] == r[4] and r[1] in [d[1] for d in record["D"]] for r in assigned)
        reserves += len(assigned)
        result, = record["F"]
        paid = record.get("A", [])
        assert result[1:7] == ["advanced", seat+1, g["round"], 0, len(paid), 0]
        assert record["J"][0][2] == result[-1]
        assert sum(p[1] == 3 for p in record["P"]) == len(paid)
        for p, a in zip((p for p in record["P"] if p[1] == 3), paid, strict=True):
            assert a[0] == p[0]+1 and a[1:6] == [p[20], p[18], p[19], p[21], 1]
        count += len(paid)
        canonical = [x for x in real[j//2000+1] if int(x["seat"]) == seat]
        before = [[int(x[k]) for k in ("command", "src", "dst", "card")] for x in canonical]
        if before != [a[1:5] for a in paid]:
            different.append(key)
        if result[7] != stamp[str(j)][1]:
            rng_diff.append(key)
        nxt = int(reviews[j]["advance"])+1+(j//2000)*2000
        if result[8] == roots[0][nxt]["input"]:
            equal.append(key)
        else:
            claims.setdefault(result[8], key)
        results[key] = result[8]
    assert len(results) == 11 and (count, reserves) == (60, 11)
    assert different == ["117_31", "374_31"] and rng_diff == ["374_31"]
    assert equal == ["205_31", "374_2", "2060_3"]
    assert results["2060_1"] == results["2060_2"]
    assert set(claims.values()) == pack["reply"].keys()
    assert [r[3] for r in pack["moves"]["117_31"]["A"]] == [15794, 11917, 12563, 12564, 12785]
    assert [r[3] for r in pack["moves"]["117_2"]["A"]] == [12993, 11917, 12563, 12564, 12785]
    for mask in (1, 2, 3):
        record = pack["moves"][f"2060_{mask}"]
        assert len(record["A"]) == 8 and sum(a[18] for a in record["A"]) == 170
        assert [d[3] for d in record["D"]] == [5057, 25232, 29928]
        assert record["D"][1][4] == (1 if mask == 3 else 2)
        assert record["R"][0][2] == 48
    pairs, orders, fees = 0, 0, 0
    for key, reply in pack["reply"].items():
        j, mode = map(int, key.split("_"))
        cycle = j//2000+1
        result, = reply["F"]
        assert result[1:4] == ["player", cycle+1, 2]
        assert result[4] == result[6] == len(reply["N"]) == len(reply["B"])
        assert all(0 <= n[9] <= 96 and n[2] != 2 for n in reply["N"])
        assert sum(row[9] for row in reply["N"]) == result[7]
        assert len(reply["A"]) == result[5]
        assert reply["I"][0][5] == pack["moves"][key]["F"][0][7]
        assert reply["E"][0][5] == tail[cycle]
        pairs += result[6]
        orders += result[5]
        fees += result[7]
        baseline = [x for x in real[cycle] if int(x["tick"]) > int(reviews[j]["advance"])]
        a = [[int(s[k]) for k in ("seat", "command", "src", "dst", "card")] for s in baseline]
        b = [x[2:7] for x in reply["A"]]
        seats = {x[0] for x in a+b}
        diff = {s for s in seats if [x for x in a if x[0] == s] != [x for x in b if x[0] == s]}
        hits = [v for v in reply["A"] if v[3] in (3, 10)]
        baseline_hits = [v for v in baseline if v["command"] in ("3", "10")]
        settlement_diff = []
        for hit, expected in zip(hits, baseline_hits, strict=True):
            assert hit[2] == int(expected["seat"]) and hit[5] == int(expected["dst"])
            old_loss = [int(expected[k]) for k in ("self_loss", "other_loss")]
            if hit[14:16] != old_loss:
                settlement_diff.append([hit[2], hit[7], hit[14:16], old_loss])
        if key == "374_31":
            assert settlement_diff == [[28, 153, [10, 16], [10, 15]], [29, 158, [18, 24], [17, 25]]]
            assert diff == {30} and len(a) == len(b)+1
            pivot = a.index([30, 1, 21771, 21988, -1])
            assert a[pivot+1] == [30, 3, 21988, 21556, -1]
            assert a[:pivot] + [[30, 3, 21771, 21556, -1]] + a[pivot+2:] == b
        else:
            assert not diff and a == b and not settlement_diff
    assert (pairs, orders, fees) == (157, 1138, 13664)
    print("60 source orders, 7 distinct new handoffs, 1138 further orders to the player")


if __name__ == "__main__":
    data, reviews = sources()
    history(data[0])
    for mask, group in data.items():
        changes, counts = compare(group, data[0])
        if mask == 31:
            assert changes == {1: (1, 4), 117: (4, 1), 374: (2, 0), 2001: (1, 0), 2417: (0, 2)}
            assert [counts[k] for k in ("offers", "legal", "trees", "panels", "finish",
                                          "changed_return", "restored")] == [516, 515, 28, 36, 10, 9, 1]
            assert [(counts["before", k], counts["after", k])
                    for k in ("nodes", "visits", "counted", "rounds", "pairs")] == [
                (5632, 5540), (583, 965), (582, 965), (98, 257), (460, 819)]
        elif mask == 1:
            assert changes == {2060: (6, 5)}
    print("64 equal-state pairs, 516 identities, 515 legal, 582 to 965 tree votes, 98 to 257 shared rounds")
    completeness(data)
    follow(data, reviews)
