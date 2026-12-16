"""Read local receipts and the normal resume-world ledgers, without advancing a game."""
from collections import Counter
from pathlib import Path
import csv
import json
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from track238 import summarize


def read(p, name):
    with (p/(name+".tsv")).open(encoding="utf8") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def audit(root):
    with (root/"start.tsv").open() as f, (root/"changes.tsv").open() as g:
        data = list(csv.reader(f, delimiter="\t")) + list(csv.reader(g, delimiter="\t"))
    original = {row[1]: row for row in data if row[0] == "I"}
    checks = {(k, int(i)): row for row in data if row[0] == "H" for k, i in [row[1:3]]}
    deltas = {(k, int(i)): row for row in data if row[0] == "D" for k, i in [row[1:3]]}
    assert len(original)+len(checks)+len(deltas) == len(data)
    assert all((k, 0) in checks for k in original)
    stats = []
    for arm in range(4):
        c = Counter()
        for (key, j), h in checks.items():
            if j != arm:
                continue
            paid = int(h[3])
            assert 0 <= paid <= 96 and h[14:17] == ["1"]*3 and h[18] == h[19]
            c.update(roots=1, nodes=paid, sectors=int(h[7]), drift=int(h[8]), mode=int(h[9]),
                     strength=int(h[10]), uncertainty=int(h[11]), entropy=int(h[13]), actual=int(h[19]),
                     moved=int(int(h[8]) > 0), actual_change=int(h[19] == "1" and int(h[8]) > 0),
                     actual_mode=int(h[19] == "1" and int(h[9]) > 0))
            c["max"] = max(c["max"], paid)
            c["peak_tv"] = max(c["peak_tv"], int(h[12]))
            if not arm:
                continue
            rec = deltas[key, arm]
            assert (h[20] == checks[key, 0][20]) == bool(int(rec[14]))
            assert h[21] == checks[key, 0][21] and rec[15] == "1"
            c.update(seed_moved=1-int(rec[10]), hash_moved=1-int(rec[9]), menu_moved=1-int(rec[11]),
                     same_menu_score=int(int(rec[12]) > 0), choice=1-int(rec[13]), action=1-int(rec[14]))
        stats.append(c)

    def run(path, side):
        exp, = read(path, "experiment")
        assert exp["advisor_seed"] == "238001" and exp["player_policy"] == exp["enemy_policy"] == "enhanced"
        events = read(path, "exchanges")
        assert all(i["applied"] == "1" for i in events)
        mine = [i for i in events if side in (i["seat"], i["defender"])]
        involved = {side} | {i[k] for i in mine for k in ("seat", "defender")}
        end = {i["country"]: [int(i[k]) for k in ("cities", "units", "strength", "food")]
               for i in read(path, "rounds") if i["round"] == "6" and i["seat"] in involved}
        log = (path.parent/(path.name+".stdout.stderr")).read_text().splitlines()
        controls = [line.split("\t") for line in log if line.startswith("N\t")]
        used = [int(i[-1]) for i in controls if i[3] == "meter_nodes"]
        assert [i[-1] for i in controls if i[3] == "meter_bits"] == ["3"]*len(used)
        result = json.loads((path.parent/(path.name+".stdout")).read_text())
        assert result["round"] == 6 and result["player_won"] is None
        return dict(commands=len(read(path, "commands")), steps=result["steps"], final=end,
                    exchanges=len(events), involved=len(mine), reviews=len(used), nodes=sum(used), peak=max(used),
                    loss=sum(int(i["actor_loss" if side == i["seat"] else "victim_loss"]) for i in mine),
                    peer_loss=sum(int(i["victim_loss" if side == i["seat"] else "actor_loss"]) for i in mine))

    follow = {}
    for k, arm in (("305", 1), ("190", 2)):
        pair = [root/"episodes"/(k+"-"+label) for label in ("kept", "pruned")]
        assert deltas[k, arm][14] == "0"
        side = original[k][2]
        follow[original[k][4]] = dict(pair=[run(p, side) for p in pair],
                                     equal=[s for s in ("commands", "cities", "exchanges", "unit-lineage")
                                            if read(pair[0], s) == read(pair[1], s)])
    out = dict(history=stats, follow=follow, relay=summarize(root/"relay.tsv"))
    for name, f in (("paths", "latent.json"), ("decision", "decision-cli.json")):
        out[name] = json.loads((root/f).read_text())
    out["bills"] = {p.name: json.loads(p.read_text()) for p in sorted(root.glob("*.bill"))
                    if p.name != "decision.json.bill"}
    return out


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("enable assertions")
    print(json.dumps(audit(Path(sys.argv[1])), sort_keys=True, indent=2))
