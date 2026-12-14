"""Make a single offline HTML report from the two published ledgers. No save required."""
from pathlib import Path
import collections
import csv
import json
import sys

src = Path(sys.argv[1])
template = Path(__file__).with_name("review53-template.html")
dst = Path(sys.argv[2])


def read(name):
    with (src / (name + ".tsv")).open(encoding="utf-8-sig", newline="") as f:
        result = list(csv.DictReader(f, delimiter="\t"))
    assert result and all(None not in r and None not in r.values() for r in result)
    return result


def pack(seq, keys=None):
    header = list(seq[0]) if keys is None else keys.split()
    return [header, *[[r.get(k, "") for k in header] for r in seq]]


def short(name):
    return read("blocked53-" + name)


def totals(rows, names):
    return [sum(int(r[n]) for r in rows) for n in names.split()]


moves = short("moves")
prior = [r for r in read("draw50-actions") if r["tag"] in ("new1", "new2")]
for r in moves:
    for key in ("money", "industry", "food"):
        if r["accepted"] == "1":
            r["pay_" + key] = str(int(r[key+"0"]) - int(r[key+"1"]))
for r in prior:
    r.update(group="old" + r["tag"][-1], accepted="1", round=r["start_round"])
moves.extend(prior)
assert len({(r["group"], r["tick"]) for r in moves}) == len(moves) == 2671
for r in moves:
    assert r["command"] in ("0","1","3","4","10","13","15","17")
    assert (r["command"] == "0") == (r["accepted"] == "-1")
aggregates = {}
for group in ("play1", "play2", "old1", "old2", "36", "86", "106"):
    part = [r for r in moves if r["group"] == group]
    done = [r for r in part if r["accepted"] == "1"]
    hits = [r for r in part if r["command"] in ("3", "10")]
    seen = collections.defaultdict(set)
    links = 0
    for r in hits:
        a, b = r["seat"], r["opp_country"]
        actors = {r["unit"], r["opp_id"]}
        links += int(bool(actors & seen.get((a, b), set())))
        seen[b, a].update(actors)
    both = sum((b, a) in seen for a, b in seen) // 2
    aggregates[group] = [len(done), len(hits), both, links, *totals(done, "self_loss other_loss cities")]
for r in short("runs"):
    assert aggregates[r["group"]] == [int(r[k]) for k in "accepted battles mutual linked self_loss other_loss cities".split()]

requests = short("requests")
buckets = {}
for group in ("cut", "board", "36", "86", "106"):
    part = [r for r in requests if r["group"] == group]
    buckets[group] = [len(part), *totals(part, "changed paid0 shared added paid1")]
sample, = [r for r in requests if r["id"] == "base-r66-new-1963"]
payload = {
    "moves": pack(moves, "group tick issued round seat unit src dst command card accepted src_hp opp_id opp_country opp_hp self_loss other_loss cities claims ports pay_money pay_industry pay_food target anchor planner oep sector reserve legal uid_match next_followup"),
    "requests": buckets, "sample": sample, "stats": aggregates,
    "build": json.loads((src / "blocked53-build.json").read_text(encoding="utf-8")),
}
for key in ("tiles", "bavaria", "sites", "legal", "prices", "egypt-roots", "egypt-decisions", "events", "checks", "ballots"):
    payload[key] = pack(short(key))
payload.update(windows=pack(read("entry54-windows")), combat=pack(read("entry54-combat")),
               transfers=pack(read("entry54-cities")), entry=pack(read("soak42-entries")))
safe = json.dumps(payload, ensure_ascii=False, separators=(",", ":"))
safe = safe.replace("<", "\\u003c").replace(">", "\\u003e").replace("&", "\\u0026")
s = template.read_text(encoding="utf-8")
assert s.count("__REPORT_DATA__") == 1
s = s.replace("__REPORT_DATA__", safe)
with dst.open("x", encoding="utf-8", newline="\n") as f:
    f.write(s.rstrip() + "\n")
print("Wrote offline report", dst.name, dst.stat().st_size, "bytes")
