"""Paired handoffs into the *same* successor policy. Reuse the saved baseline side."""
from pathlib import Path
import subprocess
import sys
def prepare():
    if not __debug__:
        raise RuntimeError("checks required")
    if __name__ == "__main__":
        root = Path(sys.argv.pop(1)).resolve()
        sys.path[:0] = [str(Path(__file__).resolve().parent), str(root), str(root.parents[1] / "tools")]


prepare()
from state147 import read, sha
from results152 import responses


def schedule(b,q,earlier):
    old,_ = read(earlier,b)
    target = q / "follow"
    new,_ = read(target,target)
    for key, x in new.items():
        a = old[key]
        if a["N"][0].choice == x["N"][0].choice:
            assert a == x
            continue
        assert a["I"][0] == x["I"][0]
        start = a["I"][0]
        site = a["N"][0].target
        assert site >= 0
        assignments = [{r.uid: (r.sector, r.target, r.mission) for r in y["R"]} for y in (a,x)]
        ids = set(assignments[0]) | set(assignments[1])
        uid = min((i for i in ids if assignments[0].get(i) != assignments[1].get(i)), default=0)
        rows = []
        for y, folder in [(a,earlier), (x,target)]:
            end = y["F"][0]
            slot = y["N"][0].choice
            path = folder / "states" / (end.digest + ".ew4save")
            assert sha(path) == end.digest
            rows.append((key,slot,start.seat,start.round,uid,site,end.digest,path))
        yield rows, (a,x)


def play(q, assets, i, rows):
    folder = q / ("respond-" + str(i))
    event = folder / "events.tsv"
    proof = folder / "verified"
    if not event.exists():
        folder.mkdir(exist_ok=True)
        batch = "".join("\t".join(map(str,r))+"\n" for r in rows).encode()
        with event.open("xb") as f:
            subprocess.run([q/"window.exe",assets],input=batch,stdout=f,timeout=480,check=True)
        with proof.open("x") as f:
            print(sha(event),sha(q/"window.exe"),*(r[6] for r in rows),file=f)
    return responses(q,i,rows)


def cases(b, q, earlier, assets=None):
    for i,(rows,pair) in enumerate(schedule(b,q,earlier)):
        replies = play(q,assets,i,rows) if assets else responses(q,i,rows)
        for row,a,h in zip(rows,pair,replies,strict=True):
            assert a["F"][0].rng == h["I"][0].rng
            assert all(t.ok for t in a["A"]) and not a["F"][0].rejected
            assert all(t.seat != row[2] for t in h["B"])
            assert sha(row[7]) == row[6]
        yield rows,pair,replies


if __name__ == "__main__":
    for i,(rows,pair,replies) in enumerate(cases(*map(Path,sys.argv[1:]))):
        print(i,rows[0][0],[(g["F"][0].why,len(g["A"])) for g in replies],flush=True)
