"""Summarize two old decision cuts and the new continuation receipts. Local files stay private."""
import csv
from hashlib import sha256
import json
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("enable assertions")
here = Path(__file__).resolve().parent
x = Path(sys.argv[1])
p = x / "por"
cases = json.loads((p / "sources.json").read_bytes())
d = json.loads((here / "paths230.json").read_bytes())["cases"]


def sha(y):
    return sha256(y.read_bytes()).hexdigest()


def rows(y):
    return [line.split("\t") for line in y.read_text("utf8").splitlines()]


def take(tag):
    def loc(ext):
        return p / (tag + "." + ext)

    receipt = json.loads(loc("json").read_bytes())
    assert receipt == [sha(y) for y in (x/"advance.exe", Path(cases[tag][0]), loc("tsv"), loc("log"), loc("ew4save"))]
    if tag != "base":
        label, slot = tag.split("-")
        assert receipt[1] == d[label]["options"][int(slot)]["signatures"][0]
    ev = rows(loc("log"))
    t = list(csv.DictReader(loc("tsv").read_text("utf8").splitlines(), delimiter="\t"))
    end = ev[-1]
    assert end[:2] == ["END", "round_boundary"] and end[5] == "0" and end[7:11] == ["60","119","0","1"]
    notices = [int(k["prompt"]) for k in t if k["prompt"] != "0"]
    assert len(notices) == int(end[6]) and notices.count(1) == 2 and set(notices) <= {1, 4}
    accepted = [k for k in t if k["accepted"] == "1"]
    assert int(end[2]) == len(t) and int(end[3]) == int(end[4]) == len(accepted)
    bills = [int(k[3]) for k in ev if k[0] == "PLAN"]
    assert len(bills) == int(end[7]) and 0 <= min(bills) <= max(bills) <= 96
    out = {"seal": receipt, "prompts": notices, "expense": [len(t), len(accepted), len(bills), sum(bills), max(bills)]}
    out["frames"] = frames = []
    for frame in (k for k in ev if k[0] == "FRAME"):
        _, tick, rd, seat, _ = frame[:5]
        items = [k for k in ev if k[1] == tick]
        forces, = [k for k in items if k[0] == "FORCE"]
        assets = {k[4]: list(map(int, k[5:])) for k in items if k[0] == "ASSET"}
        reach = {k[3]: list(map(int, k[4:])) for k in items if k[0] == "REACH"}
        frames.append(dict(round=int(rd), actor=int(seat), market=list(map(int, frame[5:])),
                           units=assets, reachable=reach, forces=list(map(int, forces[4:]))))
    assert [(a["round"], a["actor"]) for a in frames] == [(117,0),(117,8),(117,9),(118,8),(118,9),(119,0)]
    out["advice"] = [[int(i) if i.lstrip("-").isdigit() else i for i in k[1:]] for k in ev if k[0] == "CHOICE"]
    keys = "tick round seat unit src dst command opp_id self_loss other_loss claims cities money0 money1".split()
    followed = {"222","72","1302","1608","1523","1553","1551","1536"}
    out["orders"] = [[int(a[k]) for k in keys] for a in accepted if a["seat"] in ("8","9") and
                     (a["unit"] in followed or a["opp_id"] in followed or a["seat"] == "9")]
    return out


def local():
    groups = {}
    data = iter(rows(x / "s3/third.log"))
    for row in rows(x / "s3/third.tsv"):
        if row[0] == "CASE":
            label = row[1]
            groups[label] = []
        if row[0] != "R":
            continue
        slot = int(row[1])
        option = d[label]["options"][slot]
        assert option["candidate"] == list(map(int, row[2:]))
        trial = []
        while True:
            attempt = next(data)
            if attempt[0] == "SUPPORT":
                break
            stop = next(data)
            assert attempt[:2] == ["TRY", str(slot)] and stop[:3] == ["END", str(slot), attempt[2]]
            if int(attempt[11]):
                trial.append(list(map(int, attempt[2:]+stop[3:])))
        assert trial == option["responses"]
        assert attempt[1] == str(slot)
        menus = []
        for _ in range(int(attempt[2])):
            menu = next(data)
            assert menu[:2] == ["MENU", str(slot)]
            menus.append(list(map(int, menu[2:])))
        raw = next(data)
        assert raw[:2] == ["RAW", str(slot)]
        groups[label].append(dict(support=list(map(int, attempt[2:])), menus=menus, raw=float(raw[2])))
    assert not list(data)
    return groups


out = dict(local=local(), run={tag: take(tag) for tag in cases})
json.dump(out, sys.stdout, separators=(",", ":"))
