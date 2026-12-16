"""Audit public receipts without the game, device, Python packages or local paths.
With an optional delivery directory, check both packages and the pristine challenge.
"""
from collections import Counter
import copy
import hashlib
import json
from pathlib import Path
import sys
import zipfile

if not __debug__:
    raise RuntimeError("run without -O")
here = Path(__file__).resolve().parent
payload = (here / "clients250.json").read_bytes().replace(b"\r\n", b"\n")
bundle = json.loads(payload)
schema = bundle["schema"]
seats = set(range(32))
watched = (2, 14, 0)


def table(kind, items):
    return [dict(zip(schema[kind], row, strict=True)) for row in items]


def account(view):
    budget = view["treasury"]
    assert len(budget) == 9
    sector = {k: (m, i) for k, m, i in view["sector"]}
    assert len(sector) == len(view["sector"])
    for j in range(2):
        assert budget[j+6] >= 0 and budget[j] == budget[j+6]+sum(f[j] for f in sector.values())
        assert all(f[j] >= 0 for f in sector.values())
    by_id = {}
    for u in table("units", view["units"]):
        assert u["uid"] not in by_id and 0 < u["strength"] <= u["maximum"]
        assert 0 <= u["replacement"] <= u["maximum"]
        by_id[u["uid"]] = u
    for row in view["visible"]:
        assert len(row) == (8 if row[1] else 2) and row[1] in (0,1)
    return sector,by_id


def ledger(rv, acts):
    before, after = rv["before"], rv["after"]
    start, end = before["treasury"], after["treasury"]
    purse, units = account(before)
    spent, final = account(after)
    paid = [0,0,0]
    for m in acts:
        for j,k in enumerate(["money","industry","food"]):
            assert start[j] - paid[j] == m[k+"0"]
            paid[j] += m[k+"0"] - m[k+"1"]
        if m["command"] == 1:
            assert m["unit"] in units and units[m["unit"]]["tile"] == m["src"]
        if m["command"] == 3:
            assert m["unit"] in units
    # In these samples the only additional sector charge is industrial replenishment.
    paid[1] += sum((q["replacement"]+2)//3 for q in final.values())
    assert paid == [start[j] - end[j] for j in range(3)]
    assert start[3:8] == end[3:8]
    return paid


def verify(e):
    key, bill, rev = e["cut"], e["bill"], e["reviews"]
    assert e["mode"] == ("normal" if key=="A1" else "fast")
    assert e["guest"] == {"A1":"arm","B1":"x86","A2":"arm","B2":None}[key]
    assert len(e["comparisons"]) == {"A1":4,"B1":4,"A2":3,"B2":1}[key]
    for _,gen,r,ver,prompt,exact in e["comparisons"]:
        assert gen >= 1 and r in (int(key[1]),1+int(key[1])) and ver == 29 and (prompt,exact) in ((0,1),(1,0))
    assert set(map(int,rev)) == seats
    encountered = [(s,k) for t,s,k,count in e["ops"]]
    assert all(t>0 and t<=bill["steps"] and count==1 for t,s,k,count in e["ops"])
    assert e["events"] == len(set(encountered))
    assert Counter(s for s,k in encountered if k=="u_considered") == Counter(seats)
    assert set(k for s,k in encountered) == {"u_considered","g_field"}
    moves = table("commands",e["commands"])
    waits = table("waits",e["waits"])
    assert bill["queued"] == bill["settled"] == len(moves) and bill["rejected"] == 0
    assert len(rev) == bill["reviews"] and not bill["prompts"]
    assert len(moves)*2+len(rev)+len(waits) == bill["steps"]
    assert sorted(j["tick"] for j in moves) == [j["tick"] for j in moves]
    ticks = {j["tick"] for j in moves+waits}
    assert len(ticks) == len(moves)+len(waits)
    assert all(q["seat"] in seats for q in moves+waits)
    for i, row in enumerate(moves):
        if row["command"] == 1:
            assert row["unit"] and row["uid_match"] == 1
        if row["command"] in (3,10):
            assert row["opp_country"] != row["seat"] and row["opp_id"] and row["unit"]
            assert 0 <= row["other_loss"] <= row["opp_hp"] and 0 <= row["self_loss"] <= row["src_hp"]
        else:
            assert row["other_loss"] == row["self_loss"] == row["splash"] == 0
        if row["next_followup"] != -1:
            nxt = moves[i+1]
            assert nxt["tick"] == row["tick"]+2 and row["command"]==1
            assert nxt["seat"]==row["seat"] and nxt["unit"]==row["unit"] and nxt["src"]==row["dst"]
            assert nxt["command"]==row["next_followup"] or (nxt["command"],row["next_followup"]) == (10,3)
    reserved, active, sent, anchored, costs = {}, set(), set(), set(), {}
    for sk,r in rev.items():
        s = int(sk)
        assert r["round"] == int(key[1]) + (s < 2)
        assert 0 <= r["nodes"] <= 96 and not r["admitted"]
        options = table("options",r["options"])
        assert len(set(o["id"] for o in options)) == len(options)
        assert all(0 <= o["nodes"] <= 96 and not o["surge"] for o in options)
        assert sum(o["nodes"] for o in options) == r["nodes"]
        chosen, = [o for o in options if o["chosen"]]
        assert chosen["feasible"] == 1 and all(chosen[k] == r[k] for k in ("label","score"))
        assert chosen["id"] == r["chosen"]
        sectors = set()
        for d in table("directives",r["directives"]):
            assert d["sector"] not in sectors and d["committed"] <= d["reviewed"] == r["round"]
            sectors.add(d["sector"])
            for u in d["reserves"]:
                assert (s,u) not in reserved and u
                reserved[s,u] = d["target"]
        if s in watched:
            costs[s] = ledger(r,[q for q in moves if q["seat"]==s])
            for tag in ("start","acted","end"):
                account(e[tag][sk])
            for target in (6797,6798,7015,7230):
                row, = [v for v in r["before"]["visible"] if v[0]==target]
                assert row[1]
    assert sum(v["nodes"] for v in rev.values()) == bill["nodes"]
    assert max(v["nodes"] for v in rev.values()) == bill["peak"]
    for q in moves+waits:
        k = q["seat"],q["unit"]
        if q["assigned"]:
            assert q["assigned"] == 1 and k in reserved
        if k in reserved:
            if q["target"] >= 0:
                assert q["target"] == reserved[k]
                anchored.add(k)
            if q.get("command") in (1,3,10):
                active.add(k)
            if q.get("command")==1:
                sent.add(k)
    assert set(reserved)-anchored == ({(30,160)} if key=="B1" else set())
    assert all(any(w["seat"]==s and w["unit"]==u for w in waits) for s,u in anchored-active)
    return [bill["nodes"],len(moves),len(waits),sum(m["command"] in (3,10) for m in moves),
            sum(m["self_loss"] for m in moves),sum(m["other_loss"] for m in moves),
            len(reserved),len(anchored),len(active),len(sent),costs]


def relationships(cuts):
    a,b,a2,b2 = cuts
    assert [e["cut"] for e in cuts]==["A1","B1","A2","B2"]
    assert a["start"]==b["start"] and a["end"]==a2["start"] and b["end"]==b2["start"]
    def unit(snap,who,uid):
        return account(snap[str(who)])[1][uid]
    def loc(e,who,uid):
        u = unit(e["end"],who,uid)
        return u["tile"],u["strength"],u["isolated"]
    assert [loc(e,2,23) for e in cuts] == [(7230,290,0),(6797,178,0),(7230,265,1),(7230,144,0)]
    assert [loc(e,2,24) for e in cuts] == [(7015,58,0),(7015,60,0),(7015,13,1),(7015,29,0)]
    assert unit(b["acted"],2,23)["strength"]==252 and unit(b["acted"],0,5)["strength"]==99
    assert unit(b2["end"],2,24)["replacement"]==9
    assert unit(a2["acted"],14,102)["strength"]==125
    for i,e in enumerate(cuts):
        acts = table("commands",e["commands"])
        fr = e["reviews"]["0"]
        bv = e["reviews"]["14"]
        f, = [o for o in table("directives",fr["directives"]) if o["sector"]==6]
        v, = [o for o in table("directives",bv["directives"]) if o["sector"]==6]
        assert (f["target"],f["reserves"])==((6797,[2,11,5,3,10]) if i%2 else (8314,[5]))
        assert v["target"] == (8314 if e["cut"]=="A2" else 6797)
        assert sum(m["other_loss"] for m in acts if m["opp_country"]==2)==[32,146,89,82][i]
    lead = [m for m in table("commands",b2["commands"]) if m["unit"]==2 and m["seat"]==0]
    assert [(m["src"],m["dst"],m["cities"],m["other_loss"]) for m in lead]==[(6795,6797,1,0),(6797,7230,0,42)]
    card, = [m for m in table("commands",b["commands"]) if m["unit"]==160 and m["seat"]==30]
    assert card["card"]==42 and card["target"]==-1
    back = [m for m in table("commands",b2["commands"]) if m["unit"]==160 and m["seat"]==30]
    assert [m["dst"] for m in back]==[22421,22638] and back[1]["other_loss"]==27


def performance(p):
    assert len(set(p["links"]))==4
    for name,values in p["abi"].items():
        assert [rec["n"] for rec in values["runs"]]==([1,2,121,122,123] if name=="arm" else [1,121,122,123])
        for z in values["runs"]:
            assert 0<z["jank"]<=z["frames"] and z["p50_ms"]<=z["p95_ms"]<=z["p99_ms"]
            if z["n"]>100:
                assert z["ms"]<=z["upper_ms"] and z["cpu_ms"]>0
    for k,w in p["clock"].items():
        assert w["round"]==int(k) and w["match"]==1 and w["peak_nodes"]<=96
        assert 0 < w["planning_ns"]+w["settle_ns"] <= w["total_ns"] <= w["wall_ns"]
        assert 0 < w["nodes"] <= w["reviews"]*w["peak_nodes"]


def negatives():
    # Internal invariants must still catch edits when bypassing the outer digest.
    count = 0
    for e in bundle["cuts"]:
        for path in [
            ("bill","queued"),("bill","steps"),("events",),("comparisons",0,3),
            ("reviews","0","nodes"),("reviews","0","options",0,schema["options"].index("nodes")),
            ("reviews","0","chosen"),("reviews","0","before","sector",0,1),
            ("reviews","0","before","visible",5,1),
            ("reviews","14","after","treasury",0),("reviews","2","before","treasury",6),
            ("reviews","14","directives",0,8,0),("ops",0,3),
            ( "commands",next(i for i,m in enumerate(table("commands",e["commands"])) if m["command"]==1),
              schema["commands"].index("uid_match"))]:
            altered = copy.deepcopy(e)
            ptr = altered
            for k in path[:-1]:
                ptr = ptr[k]
            ptr[path[-1]] += 107
            try:
                verify(altered)
            except (AssertionError,ValueError):
                count += 1
            else:
                raise AssertionError(("edit not detected", e["cut"],path))
    return count


def packages(folder):
    def file_hash(p):
        with p.open("rb") as src:
            return hashlib.file_digest(src,"sha256").hexdigest()
    challenge = "990a2b4295c2a9cedd39563068d44c2e6cd3abe053e5b386b252516dc7600a27"
    assert file_hash(folder/"challenge.ew4save")==challenge
    z = folder/"1805-Windows.zip"
    assert file_hash(z)=="63809dbe638412a771fda02ad8d18564eb54d7807d8eaa65bc2ddbfafcc2b51b"
    with zipfile.ZipFile(z) as f:
        assert f.testzip() is None
        assert hashlib.sha256(f.read("TheaterDesk/challenge.ew4save")).hexdigest()==challenge
        assert hashlib.sha256(f.read("TheaterDesk/TheaterDesk.exe")).hexdigest()==bundle["clients"]["stock/TheaterDesk/TheaterDesk.exe"]
    apk = folder/"1805-Android.apk"
    assert file_hash(apk) == bundle["clients"]["apk/ew4-independent-dev.apk"]
    with zipfile.ZipFile(apk) as f:
        assert f.testzip() is None
        for folder_name,key in (("arm64-v8a","arm"),("x86_64","x86")):
            libs = [name for name in f.namelist() if name.startswith(f"lib/{folder_name}/")]
            assert bundle["performance"]["abi"][key]["library"] in {hashlib.sha256(f.read(name)).hexdigest() for name in libs}


if __name__=="__main__":
    assert hashlib.sha256(payload).hexdigest()=="d0cfd5d147fc83d14ffc583b3f042ce07e25c4e27a3b067b877a6e40c3e6f5ab"
    assert bundle["pin"]=="a52729d89ba9758e7f6b9fbe6497449ec294675c"
    assert set(map(int,bundle["seats"]))==seats
    for entry in bundle["cuts"]:
        print(entry["cut"],verify(entry))
    relationships(bundle["cuts"])
    performance(bundle["performance"])
    if len(sys.argv)>1:
        packages(Path(sys.argv[1]))
    print("OK, rejected",negatives(),"independent edits")