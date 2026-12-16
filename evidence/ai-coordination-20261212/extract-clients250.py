"""Extract the four played handovers. RC source observations only, no simulation."""
from pathlib import Path
import csv
import hashlib
import json
import re
import sys

if not __debug__:
    raise RuntimeError("Need assertions")
x = Path(sys.argv[1])
out = Path(sys.argv[2])
d = x / "absent"
cuts = ["A1", "B1", "A2", "B2"]
actors = {2: 3, 14: 15, 0: 1}
qual = json.loads((x / "qualification.json").read_text())
av = "tick seat unit src dst command card via planner target sector before after assigned uid_match opp_id opp_country opp_hp src_hp self_loss other_loss splash claims cities ports money0 money1 industry0 industry1 food0 food1 prior_followup next_followup sector oep attackable".split()
wv = "tick seat unit src via target sector assigned guard legal closer oep attackable".split()
ov = "id label feasible surge nodes visits horizon stage replies base expected worst switch score chosen".split()
schema = {
    "commands": av, "waits": wv, "options": ov,
    "directives": "sector mission target priority floor_gold floor_industry committed reviewed reserves".split(),
    "treasury": "gold industry food support grant_gold grant_industry free_gold free_industry contacts".split(),
    "sector": ["sector","gold","industry"], "units": "uid tile sector strength isolated movement last_supply replacement maximum".split(),
    "visible": "tile direct host force uid strength structure sector".split(),
}


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def read(path):
    return json.loads(path.read_text("utf8"))


def number(s):
    return int(s) if re.fullmatch("-?[0-9]+", s) else s


def tsv(path):
    with path.open(encoding="utf8", newline="") as f:
        return [{k: number(v) for k, v in row.items()} for row in csv.DictReader(f, delimiter="\t")]


def pick_views(rows, tag, actor):
    def lines(key):
        return [[number(v) for v in y[3:]] for y in rows if y[0] == key and y[1] == tag and int(y[2]) == actor]
    equip, = lines("nation")
    return dict(treasury=equip[1:], sector=lines("sector"), units=lines("unit"), visible=lines("sight"))


def prepare(key):
    c, n = key[0], int(key[1])
    game = x / ("proof" if c == "A" else "second")
    trace = game / f"actual-{n}.log"
    raw = game / f"actual-{n}.tsv"
    check = game / f"compare-{n}.log"
    folder = game / f"win{n+1}"
    info = read(folder / "desktop.json")
    bill = read(game / f"bill-{n}.json")
    views = d / ("postings-" + (key if key == "B2" else c) + ".tsv")
    assert sha(views) == read(d / (views.name + ".bill"))["sha"]
    tagged = [row.split("\t") for row in views.read_text().splitlines()]
    index = read(d / ("views-" + (key if key == "B2" else c) + ".json"))
    assert all(int(y[2]) == 29 for y in tagged if y[0] == "checkpoint")
    source = dict(A1="r1relocated", B1="attack", A2="r2attack", B2="r2relocated")[key]
    start = dict(A1="challenge", B1="challenge", A2="r2ready", B2="slot-a")[key]
    stop = dict(A1="r2ready", B1="back", A2="r3ready", B2="slot-b")[key]
    assert info["sha256"] == qual["clients"]["stock/TheaterDesk/TheaterDesk.exe"]
    assert sha(folder / info["last_file"]) == bill["desktop"]
    assert sha(game / f"actual-{n}.ew4save") == bill["out"]
    if key == "B1":
        assert sha(game / "r1attack.ew4save") == bill["input"]
    else:
        assert index[source + ".ew4save"] == bill["input"]
    headers = [check]
    if key == "B1":
        headers.extend([x/"x86/compare-first.log", x/"x86/compare-second.log"])
    state = []
    for path in headers:
        for line in path.read_text("utf8").splitlines():
            fields = line.split("\t")
            item = {k:number(v) for k, v in (a.split("=") for a in fields if "=" in a)}
            assert all(item[a] == 1 for a in ("all","pos","turn","battle","platform","strategy"))
            state.append([Path(fields[3]).name, item["gen"], item["R"], item["v"], item["prompt"], item["before_match"]])
    st = tsv(raw)
    rec = [row.split("\t") for row in trace.read_text("utf8").splitlines()]
    assert len(st) == bill["steps"] and [r["tick"] for r in st] == list(range(1, 1+len(st)))
    assert all(r["accepted"] in (-1,1) for r in st)
    assert rec[-1][:2] == ["END","round_boundary"]
    assert list(map(int,rec[-1][2:8])) == [bill[k] for k in ("steps","queued","settled","rejected","prompts","reviews")]
    submitted = [r for r in st if r["accepted"] == 1]
    assert all(r["accepted"] != 1 or (i > 0 and st[i-1]["accepted"] == -1 and
               all(r[k] == st[i-1][k] for k in ("seat","command","card","src","dst"))) for i,r in enumerate(st))
    assert all(r["mode"] in (3,6,7) for r in st if r["accepted"] == -1)
    assert sum(r["mode"]==3 for r in st) == len(submitted)
    waits = [[r[k] for k in wv] for r in st if r["mode"] == 6]
    full = (folder/"events.log").read_text().splitlines()
    if n == 2:
        prefix = (game/"win2/events.log").read_text().splitlines()
        assert full[:len(prefix)] == prefix
        full = full[len(prefix):]
    mode = "normal" if key == "A1" else "fast"
    ops = [[int(y[1]),int(y[2]),y[3],int(y[4])] for y in rec if y[0] == "OP"]
    assert full == list(dict.fromkeys(f"mode={mode} seat={s} mask=3 event={event}" for tick,s,event,count in ops))
    guest = None
    if key != "B2":
        guest = "arm" if c == "A" else "x86"
        path = x / guest / ("events1.log" if n == 1 else "events-after.log")
        assert [line.split("): ")[-1] for line in path.read_text().splitlines() if "EW4Candidate" in line] == full
    reviews = {}
    saves = {int(z):int(y) for label,y,z in [r for r in rec if r[0] == "SAVED"]}
    checkpoints = {int(row[2]):row for row in rec if row[0] == "REVIEW"}
    assert len(saves) == len(checkpoints) == len([row for row in rec if row[0]=="REVIEW"]) == 32
    for who,tick in saves.items():
        y = checkpoints[who]
        observed = st[tick-1]
        options = [[number(a) for a in z[3:]] for z in rec if z[0] == "OPTION" and int(z[2]) == who]
        orders = [[*map(int,z[3:11]),[int(k) for k in z[11].split(",") if k]]
                  for z in rec if z[0] == "DIRECTIVE" and int(z[2]) == who]
        assert (who,1,int(y[4])) == (observed["seat"],observed["reviews"],observed["nodes"])
        assert all(int(k[1]) == tick for k in rec if k[0] == "OPTION" and int(k[2]) == who)
        assert all(int(k[1]) == int(y[1]) for k in rec if k[0] == "DIRECTIVE" and int(k[2]) == who)
        assert len(options) == int(y[5])
        entry = dict(tick=tick, round=int(y[1]), nodes=int(y[4]), admitted=int(y[6]), chosen=int(y[7]),
                     label=y[8], score=int(y[9]), panel=int(y[10]), info=y[3], options=options, directives=orders)
        if who in actors:
            for point, next_seat in (("before",who),("after",actors[who])):
                tag = f"cycle{n}step{saves[next_seat]}"
                assert index[tag + ".ew4save"] == sha(game/(tag + ".ew4save"))
                entry[point] = pick_views(tagged,tag,who)
        reviews[who] = entry
    boundaries = {label:{j:pick_views(tagged,tag,j) for j in actors}
                  for label,tag in (("start",start),("acted",source),("end",stop))}
    evidence = dict(cut=key, mode=mode, guest=guest, ms=round(info["elapsed"]*1000), events=len(full),
                    snapshot=[info["initial"],info["returned"],info["closed"]], comparisons=state, hashes=[sha(raw),sha(trace),sha(views)],
                    bill=bill, reviews=reviews, ops=ops, waits=waits, commands=[[r[k] for k in av] for r in submitted], **boundaries)
    return evidence


def performance():
    ms = {}
    for n in range(121,124):
        t = x / f"late/{n}.tsv"
        entry, = tsv(t)
        bill = read(t.with_suffix(".tsv.bill"))
        assert sha(t) == bill["sha"]
        entry.update(cpu_ns=bill["cpu_ns"],peak=bill["peak"],wall_ns=bill["ns"])
        ms[n] = entry
    states = []
    abi = {}
    for n in range(121,125):
        check = sha(x / f"arm/late{n}.ew4save")
        assert check == sha(x / f"x86/late{n}.ew4save")
        states.append(check)
    for name, path in (("arm","phone.json"),("x86","phone-x86.json")):
        args = read(x/name/"boot.json")["args"]
        assert ("-read-only" in args and read(x/name/"qemu.json")["readonly_guest"]
                and args[args.index("-cores")+1]=="2" and args[args.index("-memory")+1]=="2048")
        guest = read(x/name/"launch-identity.json")
        assert guest["apk"] == qual["clients"]["apk/ew4-independent-dev.apk"]
        data = read(x/path)
        for rec in data:
            if rec["n"]<121:
                continue
            cpu = read(x/name/f'late{rec["n"]+1}-cpu.json')
            delta = [b-a for a,b in zip(cpu["before"],cpu["after"])]
            assert abs(delta[0]//1000000 - rec["upper_ms"]) <= 1
            assert sum(delta[1:])*1000 == rec["cpu_ms"]*cpu["hz"]
        abi[name] = dict(library=guest["lib"],runs=data)
    return dict(abi=abi, clock=ms, links=states)


locations = {row["seat"]:row["country"] for row in tsv(x / "natural/g0000-2-309013039/rounds.tsv") if row["round"]==1}
bundle = dict(schema=schema, seats=locations, pin=qual["commit"], clients=qual["clients"],
              cuts=[prepare(key) for key in cuts], performance=performance())
with out.open("x",encoding="utf8", newline="\n") as file:
    json.dump(bundle,file,ensure_ascii=False,separators=(",",":"))
    file.write("\n")
print("OK", sha(out))