"""Run the next authority window from saved handoffs. One case per process."""
import subprocess
from pathlib import Path
import sys
from state147 import sha, table
from pairs152 import replay


def schedule(out, earlier, control, pairfile, roots):
    get, pairs, files = replay(out, earlier, control, pairfile, roots)
    for item in pairs + [dict(input="cycle2step405", actor=191, sector=0)]:
        key, actor = item["input"], item["actor"]
        slots = (item["assigned"], item["other"]) if "assigned" in item else (5, 1, 4, 7)
        rows = []
        for i in slots:
            group, f = get(key, i), files[key, i]
            begin, end = group["I"][0], group["F"][0]
            goal = next(d.target for d in group["D"] if d.sector == item["sector"])
            assert end.digest == sha(f)
            rows.append((key, i, begin.seat, begin.round, actor, goal, end.digest, f))
        assert len({r[2:6] for r in rows}) == 1
        yield rows


def run(args):
    assets, out, earlier, control, pairfile, roots = map(Path, args)
    schedule_rows = list(schedule(out, earlier, control, pairfile, roots))
    for i, rows in enumerate(schedule_rows):
        dest = out / ("respond-" + str(i))
        dest.mkdir(exist_ok=True)
        data = "".join("\t".join(map(str, r))+"\n" for r in rows).encode()
        events = dest / "events.tsv"
        proof = dest / "verified"
        if events.exists():
            if proof.read_text().split() != [sha(events), sha(out / "window.exe"), *(r[6] for r in rows)]:
                raise RuntimeError("response cache changed")
            continue
        with events.open("xb") as stream:
            subprocess.run([out / "window.exe", assets],input=data,stdout=stream,timeout=420,check=True)
        starts = [r for r in table(events) if r[0]=="I"]
        stops = [r for r in table(events) if r[0]=="F"]
        assert [(r[1],int(r[2])) for r in starts] == [(r[0], r[1]) for r in rows]
        assert [(r[1],int(r[2])) for r in stops] == [(r[0], r[1]) for r in rows]
        assert all(sha(r[7])==r[6] for r in rows)
        with proof.open("x") as fh:
            print(sha(events), sha(out / "window.exe"), *(r[6] for r in rows), file=fh)
        print(i, rows[0][0], [r[4:9] for r in stops], flush=True)


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("enable assertions")
    run(sys.argv[1:])
