"""Verify public tables offline. Pass --tasks to print private probe input order only."""
import csv
import hashlib
import sys
from collections import Counter, defaultdict
from pathlib import Path

HERE = Path(__file__).resolve().parent
COUNTRIES = "fra gbr aus spa rus ned pru tur usa por swe chi mhr koi bav den nap che per mar jap kor sia sax pie egy alg sik vnm pap bur hai".split()
DIGEST = {
    "states": "6400ef039698a2de042cdecbdc3b7dcf5cb16ffcb25ab4e0311e85a8addb66cc",
    "views": "018d442005f064eaa549c37be19f3ab9532c3b2e49fadfec1b5bf4c5c884d8ae",
    "offline": "908b3a1a71196f68243a708ad5af4f17029832a8b477a909da9cb27a35e5acad",
    "orders": "5e1126efd364a76ab67ab3913fe63cdc4a859ba26e0f3b67ae7e17776aee2057",
    "legs": "a6da4d5914c73ae8b81a93e5e0fade897933a54a8936e109fb197353d2306b0c",
}


def read(name):
    path = HERE / (("contact55-" if name in DIGEST else "") + name + ".tsv")
    if name in DIGEST:
        assert hashlib.sha256(path.read_bytes().replace(b"\r\n", b"\n")).hexdigest() == DIGEST[name]
    with path.open(encoding="utf-8", newline="") as stream:
        for r in csv.DictReader(stream, delimiter="\t"):
            if name in DIGEST:
                r = {k: v if k == "game" else int(v) for k, v in r.items()}
            yield r


def key(r):
    return r["game"], r["seat"]


def group(table):
    result = defaultdict(list)
    for row in read(table):
        result[key(row)].append(row)
    return result


def minimum(table, k, attr):
    return min((r[attr] for r in table[k] if r[attr] >= 0), default=99)


def verify():
    if not __debug__:
        raise RuntimeError("Assertions required")
    raw = list(read("soak42-late"))
    late = {(r["game"], COUNTRIES.index(r["country"])): r for r in raw}
    states = {key(r): r for r in read("states")}
    views, offline, orders = map(group, ("views", "offline", "orders"))
    games = {r["game"] for r in read("return43-pairs")}
    assert len(games) == 23 and len(late) == len(raw) == 736
    assert states.keys() == late.keys() == {(g, i) for g in games for i in range(32)}
    assert sum(map(len, orders.values())) == 4282
    assert sum(map(len, views.values())) == sum(map(len, offline.values())) == 1102
    assert sum(s["alive"] for s in states.values()) == 589
    for k, s in states.items():
        assert all(s[a] == int(late[k][b]) for a, b in
                   (("alive", "surviving"), ("units", "end_units"), ("cities", "cities")))
        assert s["field"] + s["ships"] + s["fort"] == s["units"]
        assert s["war"] == len(views[k]) == len(offline[k]) == len({r["other"] for r in views[k]})
        for v, o in zip(views[k], offline[k]):
            enemy = states[k[0], o["other"]]
            assert o["other"] == v["other"] and enemy["alive"] and s["alive"]
            assert 0 <= v["seen_units"] <= o["armed_target"] == enemy["units"]
            assert enemy["cities"] == v["public_cities"] >= v["cities_in_sight"]
            assert v["seen_nearest"] < 0 or 0 <= o["distance"] <= v["seen_nearest"]
            assert all(v[x] in (1, 2, 3, 4, 99) for x in ("attack_eta", "city_eta"))

    sample = [k for k, r in late.items() if r["surviving"] == "1" and r["armed"] == r["wars"] == "100"]
    idle = {k for k in sample if late[k]["attacks"] == late[k]["received"] == "0"}
    active = set(sample) - idle
    assert (len(idle), len(active)) == (399, 65)
    expected = [(k[0], k[1], v["other"], mode, v[src], v[dst])
                for k in sorted(sample) for v in views[k]
                for mode, eta, src, dst in ((1, "attack_eta", "attacker", "foe"),
                                            (0, "city_eta", "city_from", "city_target")) if v[eta] == 1]
    if sys.argv[1:] == ["--tasks"]:
        for row in expected:
            print(*row)
        return
    assert not sys.argv[1:]
    legs = list(read("legs"))
    assert len(expected) == len(set(expected)) == 196
    assert expected == [(r["game"], r["seat"], r["other"], r["attack"], r["src"], r["dst"]) for r in legs]
    for r in legs:
        assert r["lit"] and r["width"] == 216 and not r["wrap"]
        if r["hit"] == 0:
            assert r["attack"] and r["commands"] and r["can_stop"] and r["listed"] and r["steps"] > 0
            assert r["guard"] == r["other"] and r["hostile"] and r["tried"] == 1
        if r["claimed"]:
            assert not r["attack"] and r["host"] == r["other"] and r["guard"] == -1 and r["move"] == 0
            assert r["landed"] == r["dst"]
        if r["landed"] >= 0:
            assert r["commands"] and r["landed"] == r["end"]
            assert r["move"] == (-2 if r["landed"] == r["src"] else 0)
        else:
            assert not r["tried"] and (not r["can_stop"] or not r["commands"])

    for part, totals, actions, city in [
        (idle, (169, 217, 391, 0, 16, 112, 279), (7, 7, 4, 4), (110, 107, 0, 107, 104, 73, 80, 54, 92)),
        (active, (5, 60, 65, 34, 48, 41, 10), (42, 39, 38, 36), (37, 32, 1, 32, 27, 31, 17, 6, 17)),
    ]:
        def n(field):
            return sum(any(r[field] for r in views[k]) for k in part)

        fighters = {k for k in part if minimum(views, k, "attack_eta") <= 4}
        towns = {k for k in part if minimum(views, k, "city_eta") <= 4}
        disarmed = sum(bool(offline[k]) and not any(r["armed_target"] for r in offline[k]) for k in part)
        assert totals == (disarmed, n("seen_units"), n("public_cities"), n("in_range"),
                          len(fighters), len(towns), len(part - fighters - towns))
        attacks = [r for r in legs if key(r) in part and r["attack"]]
        hits = [r for r in attacks if r["hit"] == 0]
        assert actions == (len(attacks), len(set(map(key, attacks))), len(hits), len(set(map(key, hits))))
        approach = [r for r in legs if key(r) in part and not r["attack"]]
        guests = [r for r in approach if r["guard"] >= 0 and r["guard"] not in (r["seat"], r["other"])
                  and not r["hostile"]]
        assert city == (len(approach), len(set(map(key, approach))), sum(r["claimed"] for r in approach),
                        len(guests), len(set(map(key, guests))), len({(r["game"], r["dst"]) for r in guests}),
                        sum(any(x["target"] == r["dst"] for x in orders[key(r)]) for r in guests),
                        sum(r["dst"] == states[key(r)]["front"] for r in guests),
                        sum(r["end"] == r["src"] for r in guests))
        print(len(part), "seats, contacts", actions, "city approaches", city)
    assert Counter(minimum(views, k, "attack_eta") for k in idle) == {99: 383, 1: 7, 2: 5, 3: 1, 4: 3}
    assert sum(not states[k]["field"] and not states[k]["ships"] for k in idle) == 2
    assert sum(minimum(offline, k, "distance") <= 2 for k in idle) == 12
    assert sum(any(r["distance"] >= 0 for r in offline[k]) and minimum(offline, k, "distance") >= 25
               for k in idle) == 159
    misses = [r for r in legs if r["attack"] and key(r) in idle and r["hit"] != 0]
    assert [(r["seat"], r["commands"], r["morale"], r["raw"], r["refreshed"]) for r in misses] == [
        (15, 1, -3, 10, 10), (1, 0, 0, 3, 1), (21, 1, 0, 6, 3)]
    den = misses[0]
    assert any(t["reserve"] == den["identity"] == 2739 and t["source"] == den["src"] and
               t["target"] == den["dst"] and t["committed"] == 999 for t in orders[key(den)])
    assert late[key(den)]["food0"] == "100"
    print("23 archives, 1102 directed pairs, 196 conditional witnesses OK")


if __name__ == "__main__":
    verify()
