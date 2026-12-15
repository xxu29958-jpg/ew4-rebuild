"""One original state. Pick the first recorded mask where the optional role won next to its ordinary counterpart."""
from collections import defaultdict
from pathlib import Path
import subprocess
import sys

if not __debug__:
    raise RuntimeError("enable checks")
report, sources, dest = map(Path, sys.argv[1:4])
assets = Path(sys.argv[4]) if len(sys.argv) > 4 else None
sys.path.insert(0, str(report))
from state147 import types, text, layout, table, sha
from tails189 import Archive

archive = Archive(report, report)
label = "gbr-4225648176-01_r12_s10251"
group = archive.names.index(label)
book = {(x.idx[1], x.idx[2]): x for x in archive.both if x.idx[0] == group and 5 in x.market}
cut = min(i for i, t in book if t == 11 and book[i, t].winner == 8)
assert cut == 254
arms = {s: book[cut, s] for s in (10, 11)}
assert [x.winner for x in arms.values()] == [5, 8]
assert [x.paid for x in arms.values()] == [95, 95]
row, = [r for r in table(sources / "96/trace.tsv") if r[0] == label]
key, raw, path = next(r for r in table(sources / "inputs.txt") if r[0] == label)
assert row[1] == sha(Path(path)) == raw
exe = dest / "portfolio.exe"
events, checks, stamp, folder = (dest / n for n in ("orders.tsv", "checks", "first.ok", "states"))
if assets and not events.exists():
    folder.mkdir()
    batch = "".join(f"{s}\t{raw}\t{row[4]}\t{cut}\t{s}\t{path}\n" for s in arms)
    with events.open("xb") as out, checks.open("xb") as err:
        subprocess.run([exe, assets, folder], input=batch.encode(), stdout=out, stderr=err,
                       check=True, timeout=90)
    with stamp.open("x") as f:
        print(sha(events), sha(checks), sha(exe), file=f)
assert stamp.read_text().split() == [sha(events), sha(checks), sha(exe)]
expected = [(i, *v, int(x.winner == i)) for x in arms.values() for i, v in x.market.items()]
assert expected == [tuple(map(int, line.split())) for line in checks.read_text().splitlines()]
local = {s: defaultdict(list) for s in arms}
for t, arm, tick, *fields in table(events):
    if t == "U":
        local[int(arm)][t].append(tuple(map(int, fields)))
    else:
        local[int(arm)][t].append(types[t](arm, int(tick), *(v if f in text else int(v)
                                   for v, f in zip(fields, layout[t].split(), strict=True))))
for s, x in arms.items():
    a = local[s]
    start, = a["I"]
    n, = a["N"]
    end, = a["F"]
    assert start.source == raw and n.nodes == x.paid and n.info == local[10]['N'][0].info
    assert list(x.market)[n.choice] == x.winner
    assert not end.rejected and end.first == a["J"][0].digest and end.applied == len(a["A"])
    assert sha(folder / (end.digest + ".ew4save")) == end.digest
    assert all(r.eligible and r.authority and r.sector == r.received for r in a["R"])
    for p, r in zip((p for p in a["P"] if p.command >= 0), a["A"], strict=True):
        assert r.ok and r.tick > p.tick
        assert (p.command, p.src, p.dst, p.card, p.sourceuid) == (r.command, r.src, r.dst, r.card, r.uid)
if __name__ == "__main__":
    for s, a in local.items():
        print(s, a["N"], a["U"], len(a["A"]), a["F"][0].digest[:16])
    for t in ("D", "R", "Y", "A", "P", "B"):
        print(t, [a[1:] for a in local[10][t]] == [b[1:] for b in local[11][t]])
