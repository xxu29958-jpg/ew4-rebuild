"""Verify paired UK and Austrian command windows, including conditional opportunities."""
from collections import Counter, defaultdict
import csv
import hashlib
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent


def check(ok, why):
    if not ok:
        raise ValueError(why)


def read(tag):
    data = (HERE / ("window132-" + tag + ".tsv")).read_bytes().replace(b"\r\n", b"\n")
    check(hashlib.sha256(data).hexdigest() == DIGESTS[tag], tag)
    return list(csv.DictReader(data.decode("ascii").splitlines(), delimiter="\t"))


def select(rows, arm, mask=None):
    return [r for r in rows if int(r["arm"]) == arm and (mask is None or int(r["mask"]) == mask)]


def uk(data, total, arm):
    actions = select(data["orders"], arm)
    own = [r for r in actions if r["seat"] == "1"]
    attacks = [r for r in own if r["command"] == "3"]
    against = [r for r in actions if r["command"] == "3" and r["opp_country"] == "1"]
    check(len({r["tick"] for r in actions}) == len(actions), "duplicate order")
    check(all(r["splash"] == "0" for r in attacks + against), "area damage needs separate accounting")
    mutual = {r["opp_country"] for r in attacks} & {r["seat"] for r in against}
    def count(rows, k):
        return sum(int(r[k]) for r in rows)
    measured = (len(own), len(attacks), len(against), len(mutual),
                count(attacks, "self_loss") + count(against, "other_loss"),
                count(attacks, "other_loss") + count(against, "self_loss"),
                count(own, "claims"), count(own, "cities"))
    check(measured == tuple(int(total[x]) for x in "own hits received mutual self_loss peer_loss claims cities".split()),
          "battle or capture totals")
    check(count([r for r in attacks if r["opp_id"] == "262"], "other_loss") == 60, "defender")
    oep = select(data["oep"], arm)
    options = select(data["portfolio"], arm)
    menu = Counter(r["tick"] for r in options)
    check(sum(int(r["options"]) for r in oep) == len(options), "local plan")
    check(all(menu[t] == sum(int(o["options"]) for o in oep if o["tick"] == t) for t in menu), "local options")
    [vacancy] = select(data["vacancy"], arm)
    eligible = select(data["arrival"], arm)
    check(int(vacancy["applied"]) == len(eligible) and vacancy["followup"] == "0", "precommit boundary")
    if arm == 10:
        check(not eligible and any(r["tick"] == "29" and r["conditional"] == "1" and r["landing"] == "5057"
                                   for r in options), "occupied during planning")
        check(any(r["seat"] == "5" and r["dst"] == "5057" and r["card_result_unit"] == "748" and
                  int(r["money0"]) - int(r["money1"]) == 155 for r in actions), "recruit after vacancy")
    else:
        check({r["unit"] for r in eligible} == {"599", "15"}, "arriving choices")
        check(any(r["tick"] == "35" and r["conditional"] == "0" and r["landing"] == "5057"
                  for r in options), "immediate entry")
        check(any(r["tick"] == "36" and r["unit"] == "599" and r["dst"] == "5057" and r["cities"] == "1"
                  for r in own), "realized capture")
    print("UK", arm, measured, "eligible", len(eligible), "money/industry",
          count(own, "money1") - count(own, "money0"), count(own, "industry1") - count(own, "industry0"))
    return [(r["command"], r["unit"], r["src"], r["dst"], r["card"]) for r in own]


def verify():
    data = {tag: read(tag) for tag in DIGESTS}
    parent = runpy.run_path(str(HERE / "verify-selection129.py"))
    import contextlib
    import io
    with contextlib.redirect_stdout(io.StringIO()):
        table = parent["portfolio"]()
    check(len(data["totals"]) == 6, "arm coverage")
    for mask in (510, 1935, 2399):
        pair = []
        for arm in (10, 11):
            [r] = select(data["totals"], arm, mask)
            old = table[r["case"], mask, arm]
            roots = select(data["offers"], arm, mask)
            winner, = [e for e in roots if e["won"] == "1"]
            check(len(roots) == len({e["original"] for e in roots}) == arm - 2 and
                  winner["points"] == r["score"] and int(winner["original"]) == int(r["winner"]) == old.winner and
                  sum(int(e["cost"]) for e in roots) == int(r["paid"]) == old.paid <= 96, "root ledger")
            check(all(d["winner"] == r["winner"] for d in select(data["directives"], arm, mask)), "directives")
            draws = defaultdict(list)
            cursor = int(r["screening"]) + int(r["deeper"])
            for row in select(data["final"], arm, mask):
                check(int(row["before"]) == cursor <= int(row["after"]) <= int(row["limit"]) <= 96, "cursor")
                cursor = int(row["after"])
                draws[row["draw"]].append(row)
            check(cursor == old.paid, "terminal charge")
            complete = [g for g in draws.values() if len(g) == old.final_size and all(r["complete"] == "1" for r in g)]
            check(len(complete) == int(r["draws"]) == old.completed4 and
                  all(sum(1 << int(v["original"]) for v in group) == old.stage3_ids for group in complete), "shared draw")
            if mask == 510:
                pair.append(uk(data, r, arm))
            else:
                pair.append(tuple(r[k] for k in ("commands_sha", "rng_sha", "state_sha")))
        if mask == 510:
            check(pair[0][:3] == pair[1][:3] and pair[0][3] != pair[1][3], "first differing command")
        else:
            check(pair[0] == pair[1], "unrelated control")
    print("two controls equal within pairs, 6 completed windows")


DIGESTS = {
    "arrival": "1d49610e33b57418e27d41724c5c46f899892714d4f74a1400a63d95380f4c06",
    "directives": "44b81cd7021dea3595e638ad25d6cb5b916b736e28275b54ad1224964f563397",
    "final": "cb5f31bdd8f9c115c143d1429de09ab5dceff781dbc28d4b5fb1626648f34263",
    "oep": "59369f828dc79801b8b6710f12e7dbead5c8ac6d8e5410eb8474748774fa67b4",
    "offers": "9c288229b56a88c996ba9963736707e0d934136c94b05f2aa210f3b9b412999e",
    "orders": "945208ae9d7ec9575163adcc0049280e0e2004114a175c9818dc9a142c0d82dd",
    "portfolio": "2f865c89a033b243f0c6fb3e94f8cd1c897e5724a9028c771c126d1c26b6c6b9",
    "totals": "fb4c982c601179f7277f42e5893423158a8a11300603c88e582ceadf75759d2d",
    "vacancy": "3a9cd50be5c2d2f47195242c17c12aa4bc26693803ca2b1d6a424a92835d36ad"
}


if __name__ == "__main__":
    verify()
