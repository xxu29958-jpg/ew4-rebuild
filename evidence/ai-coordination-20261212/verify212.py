"""Check the decision, command and random stream ledgers against release 206."""
import csv
from collections import defaultdict
from pathlib import Path
import sys
import hashlib
import json

if not __debug__:
    raise RuntimeError("Checks require assertions")
HERE = Path(__file__).resolve().parent


def read(folder, table):
    path = folder / ("release206-" + table + ".tsv")
    return list(csv.DictReader(path.read_text(encoding="utf8").splitlines(), delimiter="\t"))


def assemble(scratch):
    rows = defaultdict(lambda:defaultdict(list))
    ends = json.loads((scratch / "identity.json").read_text())
    for tag, key, index, *fields in csv.reader((scratch / "orders.raw").read_text(encoding="utf8").splitlines(),
                                               delimiter="\t"):
        # The original scenario observer already uses Z for a sector snapshot.
        if tag == "Z" and len(fields) == 22:
            continue
        if tag in ("N","Q","A","Z"):
            row = fields if tag != "A" else [index] + fields[:5] + fields[12:]
            rows[key][tag].append(row)
        if tag == "I":
            assert index == "0" and fields[0] == "29" and fields[-2] == ends[key][0]
            rows[key]["input"] = fields[-2]
            rows[key]["tag"] = fields[-1]
        if tag == "F":
            assert fields[0] == "advanced" and fields[5] == "0"
            assert fields[-2] == ends[key][1]
            assert fields[-2] == hashlib.sha256((scratch / "states" / (fields[-2]+".ew4save")).read_bytes()).hexdigest()
            rows[key]["end"] = fields[-2]
            rows[key]["accepted"] = int(fields[4])
    return rows


def check(folder, rows):
    assert set(rows) == {"1_1", "1_117", "1_205", "1_374", "1_486", "2_60", "2_417"}
    reviews = read(folder, "reviews")
    options = read(folder, "options")
    steps = read(folder, "steps")
    nopt = nstep = ncmd = oep = nodes = 0
    for key, row in rows.items():
        cycle, start = key.split("_")
        review, = [r for r in reviews if (r["cycle"], r["tick"]) == (cycle, start)]
        selected, = row["N"]
        assert selected[:6] == [review[k] for k in ("seat", "battle_round", "info", "nodes", "winner", "label")]
        end = int(review["advance"])
        def same(r):
            return r["cycle"] == cycle and r["seat"] == review["seat"]
        proposals = [r for r in options if same(r)]
        keys = "id feasible base nodes visits depth total chosen mean tail switch stage replies label".split()
        assert row["Q"] == [[p[k] for k in keys] for p in proposals], (key,"proposals")
        assert int(review["nodes"]) <= 96 and len(proposals) == int(review["candidates"])
        events = [r for r in steps if same(r) and int(start) <= int(r["tick"]) <= end]
        assert len(events) == end-int(start)+1
        assert [r["rng"] for r in events] == [v for v, in row["Z"]], (key, "trajectory")
        orders = [r for r in events if r["accepted"] != "-1"]
        assert row["accepted"] == len(row["A"]) == len(orders)
        for obs, s in zip(row["A"], orders):
            assert s["accepted"] == "1" and int(obs[0]) == int(s["tick"])-int(start)+1
            assert obs[1:6] == [s[k] for k in ("command", "src", "dst", "card", "accepted")]
            assert obs[6:9] == [s[k] for k in ("self_loss", "other_loss", "splash")], (key, obs, s)
            assert obs[-1] == s["same_rng"]
            assert list(map(int,obs[-4:-1])) == [int(s[k+"0"])-int(s[k+"1"]) for k in ("money","industry","food")]
        assert all(len(row[x]) == 64 for x in ("input","end"))
        nopt += len(proposals)
        nstep += len(events)
        ncmd += len(orders)
        nodes += int(review["nodes"])
        oep += sum(r["planner"] == "oep_tactics" for r in orders)
        print(key, row["tag"], review["nodes"], len(proposals), len(events), len(orders))
    print("nodes, proposals, RNG steps, orders, OEP orders", nodes,nopt,nstep,ncmd,oep)
    assert (nodes, nopt, nstep, ncmd, oep) == (606, 57, 135, 49, 22)


if __name__ == "__main__":
    if len(sys.argv) == 3:
        folder, scratch = map(Path,sys.argv[1:])
        rows = assemble(scratch)
        check(folder, rows)
        with (HERE / "windows212.json").open("x", encoding="utf8", newline="\n") as out:
            json.dump(rows, out, indent=1, sort_keys=True)
            out.write("\n")
    else:
        raw = (HERE / "windows212.json").read_bytes().replace(b"\r\n",b"\n")
        assert hashlib.sha256(raw).hexdigest() == "d585bcd68f50e862dba86284a9cd86a3102aaaa06abf3a6eb3e255585d23f7e4"
        check(HERE, json.loads(raw))
