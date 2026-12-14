"""Check the published 854f034 evidence offline. No game, network, private save or clock access."""
import csv
import hashlib
import json
import re
from collections import Counter, defaultdict
from pathlib import Path

if not __debug__:
    raise SystemExit("Run without -O so the checks apply.")
root = Path(__file__).resolve().parent


def sha(s):
    return hashlib.sha256(s.encode("utf8")).hexdigest()


def table(name, series="draw50"):
    with (root / f"{series}-{name}.tsv").open(encoding="utf8", newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def cols(r, fields):
    return tuple(r[k] for k in fields.split())


def count(items, field):
    return sum(int(x[field]) for x in items)


def check_decisions():
    manifest = table("decisions", "budget96")
    data = table("decisions")
    assert len(data) == len(manifest) == len({x["key"] for x in data}) == 380
    assert len({x["source"] for x in manifest}) == 20
    assert len({x["seat"] for x in data}) == 32
    for x, m in zip(data, manifest):
        assert x["key"] == m["source"] + "_" + m["seat"]
        assert cols(x, "round seat") == cols(m, "round seat")
        assert x["off_pre"] == x["off_post"] and int(x["allied"]) > 0
        assert x["ok"] in {"1", "-1"} and x["info"] == x["old_sample"]
        for a in ["old", "new"]:
            assert 0 < int(x[a+"_nodes"]) <= 96
            assert (x["ok"] == "1") == (x[a+"_cmd"] != "-")
        if x["ok"] == "1":
            assert x["pre_rng"] == x["rng"]
        if x["rng"] != x["settled_rng"]:
            assert x["old_cmd"] == x["new_cmd"] and x["old_cmd"].startswith("3,")
        if x["old_orders"] == x["new_orders"]:
            for k in ("cmd", "plan_sha256", "end_sha256"):
                assert x["old_"+k] == x["new_"+k]
    assert count(data, "u") == 3
    assert sum(x["ok"] == "1" for x in data) == 371
    assert sum(x["pre_rng"] != x["rng"] for x in data) == 3
    assert sum(x["rng"] != x["settled_rng"] for x in data) == 2
    for k, total in dict(sample=380, ranking=274, score=238, draws=7, nodes=44,
                         chosen=12, orders=12, cmd=3, plan_sha256=12, end_sha256=12).items():
        assert sum(x["old_"+k] != x["new_"+k] for x in data) == total, k
    for t in table("cost"):
        label, mode = t["tag"].split("-")
        tag = "old" if label == "before" else "new"
        ns = tag+"_ns" if mode == "on" else ("off_pre_ns" if label == "before" else "off_post_ns")
        times = sorted(int(x[ns]) for x in data)
        assert tuple(map(int, cols(t, "lower_median_ns p95_ns max_ns"))) == (times[189], times[360], times[-1])
        assert int(t["max_nodes"]) == 96
        if mode == "on":
            assert count(data, tag+"_nodes") == int(t["nodes"])
    quotes = table("quotes")
    changed = {x["key"]: x for x in data if x["old_cmd"] != x["new_cmd"]}
    assert Counter(x["key"] for x in quotes) == {k: 2 for k in changed}
    for q in quotes:
        key = "old_cmd" if q["arm"] == "before" else "new_cmd"
        assert tuple(changed[q["key"]][key].split(",")[1:5]) == cols(q, "seat src dst card")
        assert q["legal"] == q["applied"] == "1"
        if q["recruit"] == "1":
            assert int(q["price"]) == -int(q["cash_delta"])
            assert int(q["industry"]) == -int(q["industry_delta"])
            assert cols(q, "after_movement after_attack_blocked") == ("0", "1")
    print("380 paired cuts, 371 settled per arm, 12 different order vectors, 3 different first commands")
    return {x["key"]: x for x in data}


def objectives(s):
    out = {}
    for part in re.findall(r"\[([^]]+)\]", s):
        items = re.split(r"[rd]", part, maxsplit=1)[0].split(",")
        assert len(items) == 10 and items[0] not in out
        out[items[0]] = items[1:] + [re.findall(r"r(\d+)", part), re.findall(r"d(\d+@\d+)", part)]
    return out


def check_pools(data):
    groups = defaultdict(list)
    for r in table("roots"):
        groups[(r["key"], r["version"], r["arm"])].append(r)
    def choice(rows):
        winner, = [x for x in rows if x["won"] == "1"]
        return winner
    for (key, ver, mode), rows in groups.items():
        w = choice(rows)
        assert count(rows, "nodes") == int(w["total"]) <= 96
        assert all(x["legal"] == "1" or int(x["nodes"]) == 0 for x in rows)
        assert len({(x["type"], x["plan"]) for x in rows}) == len(rows)
        if mode == "11":
            tag = "old" if ver == "c8312c2" else "new"
            assert sha(w["plan"]) == data[key][tag+"_orders"]
            assert w["row"] == data[key][tag+"_chosen"] and w["total"] == data[key][tag+"_nodes"]
            encoded = "".join(f"{v['row']}/{v['legal']}/{v['reason']}/{int(v['type']=='W')}/{v['plan']}|" for v in rows)
            assert sha(encoded) == data[key]["pool"]
        if mode.startswith("shared"):
            assert w["preparations"] == w["initial_worlds"] == "1"
    changes = Counter()
    for key, r in data.items():
        if r["old_orders"] == r["new_orders"]:
            continue
        a, b = [objectives(choice(groups[key, ver, "11"])["plan"]) for ver in ["c8312c2", "854f034"]]
        assert a.keys() == b.keys() and r["u"] == "0"
        delta = [k for j, k in enumerate("mission target priority money industry food start review lead reserve departure".split())
                 if any(a[z][j] != b[z][j] for z in a)]
        assert delta
        changes.update(delta)
    assert changes == dict(target=7, mission=2, start=2, priority=9, money=9, industry=9, reserve=8)
    for key, charge in {"r31_4": 10, "r66_1": 1, "r66_2": 1}.items():
        def roots(arm):
            return groups[key, "854f034", arm]
        def normalized(rows, fields):
            return sorted(cols(x, fields) for x in rows)
        for a, b in [("10", "shared-minus-U"), ("11", "shared")]:
            fields = "plan type legal reason stage visits depth nodes base score won"
            assert normalized(roots(a), fields) == normalized(roots(b), fields)
        off = roots("10")
        on = [x for x in roots("11") if x["type"] != "U"]
        u, = [x for x in roots("11") if x["type"] == "U"]
        assert len(on) == len(off) == 12 and int(u["nodes"]) == charge and u["won"] == "0"
        fields = "plan type legal stage"
        assert normalized(off, fields) == normalized(on, fields) and choice(on)["plan"] == choice(off)["plan"]
        if key == "r31_4":
            assert cols(choice(off), "draws finalists total") == ("2", "2", "83")
            assert cols(choice(on), "draws finalists total") == ("1", "3", "70")
        else:
            assert normalized(off, "plan nodes score") == normalized(on, "plan nodes score")
    print("7 target changes, 8 reserve changes, 3 matched U controls with one preparation per shared pair")


def check_uk():
    trials = table("cross")
    assert len(trials) == 40
    roots = defaultdict(list)
    for r in table("candidates"):
        roots[cols(r, "version side mask")].append(r)
    fingerprints = {0: "609685129556201088", 1: "2725244959793099498"}
    equal = set()
    for x in trials:
        s, mask = int(x["side"]), int(x["mask"])
        changed = s ^ bool(mask & 4)
        assert mask in [0, 8, 1, 2, 4, 3, 5, 6, 7, 15]
        assert x["info"] == fingerprints[changed]
        r = roots[cols(x, "version side mask")]
        assert len(r) == count(r, "legal") == 12 and count(r, "nodes") == int(x["nodes"])
        assert r[int(x["winner"])]["score"] == x["score"]
        if x["version"] == "854f034":
            expected = ("5", "5919", "69", "1771")
            equal.add(tuple(cols(i, "row label visits nodes score sector6_target") for i in r))
        else:
            expected = ("9", "6775", "70", "1748") if changed else ("5", "5919", "69", "1772")
        assert cols(x, "winner target nodes score") == expected
    assert len(roots) == len(trials) and len(equal) == 1
    assert Counter(r["mask"] for r in table("diff-tiles")) == {"0": 2, "1": 2, "2": 2, "4": 2, "8": 8}
    for r in table("diff-tiles"):
        assert r["ownerA"] == r["ownerB"]
        assert (int(r["sightA"]) > 0) == (int(r["sightB"]) > 0)
    controls = table("sampling")
    assert len({cols(x, "info draw_seed") for x in controls}) == 4
    for x in controls:
        assert x["info"] == fingerprints[int(x["side"])] and x["draw_seed"] == fingerprints[int(x["draw_from"])]
        assert cols(x, "size canonical admitted draws depth finalists") == ("12", "8", "0", "2", "4", "3")
        assert sum(int(x["stage"+str(i)]) for i in range(1, 4)) == int(x["nodes"])
        r = [z for z in table("stages") if cols(z, "side draw_from") == cols(x, "side draw_from")]
        assert len(r) == count(r, "legal") == 12 and count(r, "nodes") == int(x["nodes"])
        assert [z["row"] for z in r if z["stage"] == "3"] == ["5", "9", "10"]
        assert cols(r[4], "stage score") == ("2", "1774")
        assert [r[i]["score"] for i in (5, 9, 10)] == (
            ["1772", "1752", "1752"] if x["draw_from"] == "0" else ["1746", "1748", "1748"])
        assert x["winner"] == ("5" if x["draw_from"] == "0" else "9")
    orders = table("uk-orders")
    assert sorted(cols(x, "row target reserves") for x in orders
                  if x["sector"] == "6" and x["row"] in ("5", "9", "10") and x["side"] == "0") == [
        ("10", "6775", "-"), ("5", "5919", "702"), ("9", "6775", "297")]
    print("20 UK swaps per version, four board/draw crossings, distinct commitment fingerprints")


def check_actions():
    runs = {r["tag"]: r for r in table("runs")}
    data = defaultdict(list)
    for x in table("actions"):
        data[x["tag"]].append(x)
        assert x["command"] != "1" or x["uid_match"] == "1"
    assert len(runs) == len(data) == 10
    def fight(tag):
        return [v for v in data[tag] if v["command"] in ("3", "10")]
    for tag, r in runs.items():
        entries = data[tag]
        assert len(entries) == int(r["accepted"]) and r["rejected"] == "0" and int(r["peak"]) <= 96
        assert len({x["tick"] for x in entries}) == len(entries)
        assert len(fight(tag)) == int(r["hits"])
        for k in ("self_loss", "other_loss", "splash"):
            assert count(fight(tag), k) == int(r[k])
        for k in ("claims", "cities", "ports"):
            assert count(entries, k) == int(r[k])
    def same_attacks(tag):
        return [cols(x, "seat unit src dst command src_hp opp_id opp_country opp_hp self_loss other_loss splash")
                for x in fight(tag)]
    assert same_attacks("legacy31") == same_attacks("move31")
    assert same_attacks("legacy32") == same_attacks("move32") == same_attacks("britainB")
    assert len(fight("move31")) + len(fight("britainB")) == 101
    assert runs["britainB"]["rng_last"] == runs["move32"]["rng_last"]
    def orders(tag, seat):
        return [cols(x, "unit src dst command card target assigned reserve src_hp opp_id self_loss other_loss")
                for x in data[tag] if x["seat"] == str(seat)]
    assert orders("britainA", 1) == orders("britainB", 1)
    assert [i for i in range(28) if orders("move32", i) != orders("britainB", i)] == [1]
    for name, total, moves, cards, claims in [("move32", 45, 36, 4, 2), ("britainB", 43, 30, 8, 0)]:
        uk = [x for x in data[name] if x["seat"] == "1"]
        assert len(uk) == total and sum(x["command"] == "1" for x in uk) == moves
        assert sum(x["command"] == "4" for x in uk) == cards and count(uk, "claims") == claims
    for tag in ["legacy31", "legacy32", "move31", "move32", "britainB"]:
        movements = [z for z in data[tag] if z["command"] == "1" and z["next_followup"] == "4"]
        index = {int(z["tick"]): z for z in data[tag]}
        records = [v for v in table("transport") if v["tag"] == tag]
        assert len(records) == len(movements)
        for x, rec in zip(movements, records):
            assert x["tick"] == rec["tick"]
            v = index.get(int(x["tick"])+2)
            paid = bool(v and cols(v, "command card dst unit") == ("4", "46", x["dst"], x["unit"]))
            assert int(rec["paid"]) == paid
            if paid:
                assert rec["cost"] == v["pay_money"]
        assert (len(records), count(records, "paid")) == {
            "legacy31": (18, 8), "legacy32": (11, 1), "move31": (8, 8), "move32": (2, 2), "britainB": (2, 2)}[tag]
    def flips(prev, curr):
        first = {cols(r, "seat unit src dst") for r in data[prev] if r["command"] == "1"}
        return first & {cols(r, "seat unit dst src") for r in data[curr] if r["command"] == "1"}
    a, b, c = flips("legacy31", "legacy32"), flips("move31", "move32"), flips("move31", "britainB")
    assert (len(a), len(b), len(c), len(a-b), len(b-a), len(b-c), len(c-b)) == (27, 25, 27, 7, 5, 2, 4)
    assert len(fight("new1")) == len(fight("new2")) == 49
    new = {int(x["tick"]): x for x in data["new2"]}
    assert cols(new[533], "unit card src assigned pay_money pay_industry") == ("11", "42", "7013", "1", "20", "15")
    assert cols(new[540], "unit dst opp_id opp_hp self_loss other_loss") == ("2", "7015", "24", "55", "23", "55")
    assert cols(new[542], "unit dst assigned cities") == ("5", "7448", "1", "1")
    assert any(cols(r, "tag round seat sector target units") == ("new2", "3", "0", "6", "7448", "5,11")
               for r in table("directives"))
    print("Ordered French and Austrian outcomes checked. 101 unchanged attacks in the R31 and R32 transport windows.")


def check_returns():
    old = table("returns", "choice47")
    def signature(x):
        return cols(x, "round seat unit prior_tick tick start via target mission")
    source = {signature(x) for x in old if x["same_order"] == x["equal_distance"] == "1" and
              all(x[k] == "0" for k in "hp_change two_turn_attacks visits claims_first claims_back".split())}
    current = table("returns")
    assert len(old) == 224 and len(current) == 67 and {signature(x) for x in current} == source
    valid = []
    for x in current:
        assert x["direct_measurement"] == str(int(x["start"] == x["out_anchor"] and x["via"] == x["back_anchor"]))
        if x["direct_measurement"] == "1":
            valid.append(x)
            assert x["out_reserve"] == x["back_reserve"]
    assigned = [x for x in valid if x["out_reserve"] == "1"]
    rest = [x for x in valid if x["out_reserve"] == "0"]
    assert len(assigned) == 28 and all(x["out_before"] in ["1", "2"] and
                                      x["out_closer"] == x["back_closer"] == "0" for x in assigned)
    assert len(rest) == 36 and Counter((int(x["out_closer"]) > 0, int(x["back_closer"]) > 0) for x in rest) == {
        (True, True): 20, (False, True): 6, (True, False): 1, (False, False): 9}
    options = table("routes")
    assert len(options) == 44
    for r, dest, value in [("31", "18731", "10"), ("32", "18733", "22")]:
        rows = [v for v in options if v["round"] == r and v["unit"] == "196"]
        best = max((v for v in rows if v["blocked"] == "0"), key=lambda v: int(v["score"]))
        assert (best["landing"], best["score"]) == (dest, value)
    print("67 returns, 64 comparable decision anchors, 28 near-target reserves")


def check_clients():
    build = json.loads((root/"draw50-build.json").read_text(encoding="utf8"))
    assert build["head"] == "854f03412ecc6457f860e7c0655ca8e475409528"
    assert build["config"] == {"enhanced_GU": "11", "comparison_nodes": 96, "save_version": 29}
    assert not build["physical_phone_verified"] and not build["long_run_includes_this_revision"]
    assert build["android"]["loaded_arm64"] == build["android"]["libraries"]["lib/arm64-v8a/libew4_android.so"]
    assert build["android"]["signed_apk_on_device"] == build["sha256"]["1805-Android.apk"]
    assert build["windows"]["executable"] == build["sha256"]["1805-Windows/TheaterDesk.exe"]
    assert all(len(set(build[k])) == 2 for k in ["windows_processes", "android_processes"])
    events = table("activation")
    assert Counter(e["mode"] for e in events) == build["paired_modes"] == {"normal": 44, "fast": 48}
    assert Counter(e["event"] for e in events) == build["load_events"] == {"g_field": 28, "u_considered": 64}
    assert len(set(cols(e, "mode seat mask event") for e in events)) == len(events)
    assert all(e["mask"] == "3" for e in events)
    assert len(table("saves")) == 11 and all(x["version"] == "29" for x in table("saves"))
    checks = table("checks")
    assert len(checks) == 7
    for row in checks:
        assert tuple(x.split("=")[1] for x in cols(row, "version seat game_state position turn battle_rng platform_rng strategy_rng")) == (
            "29", "2", "1", "1", "1", "1", "1", "1")
    trace = table("linked")
    assert len(trace) == 4 and all(set(cols(x, "state board turn battle platform strategy")) == {"1"} for x in trace)
    tests = table("tests")
    assert len(tests) == 66 and tests[0]["result"] == "expected_failure"
    names = [{x["item"] for x in tests if x["build"] == col and x["result"] == "pass"} for col in ["ON", "OFF"]]
    assert len(names[0]) == 32 and names[0] == names[1]
    print("32 named checks in each build, 92 activation events, 7 paired snapshots, 4 archived handovers")


if __name__ == "__main__":
    check_pools(check_decisions())
    check_uk()
    check_actions()
    check_returns()
    check_clients()
