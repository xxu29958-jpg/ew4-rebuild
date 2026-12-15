"""Matched offline interventions. Only one reserve binding changes in the strict arms."""
from pathlib import Path
import sys
import subprocess
from run147 import source
from state147 import read, table, sha

if not __debug__:
    raise RuntimeError("enable assertions")


def create(repo, src, out):
    here = Path(__file__).resolve().parent
    seat = (src / "country147.cpp").read_text(encoding="utf8")
    search = (repo / "src/rules/theater_ismcts.cpp").read_text(encoding="utf-8")
    call = "    ew4::search::run(model, limits, canonical_count, trace);"
    assert search.count(call) == 1
    search = search.replace(call, """    if (!limits.staged || limits.max_node_budget != 96)
        throw std::logic_error("unexpected route");
    extern void replay_choice152(JointDecisionTrace&);
    replay_choice152(trace);
    extern void observe_context147(const std::vector<SectorData>&,const CombatSnapshot&,int);
    observe_context147(sectors, board, country);""")
    for a,b in (
        ("int main(int argc", (here / "bind152.inc").read_text(encoding="utf-8")+"\nint main(int argc"),
        ("key>>hash>>ready>>planned>>settled>>std::ws", "key>>hash>>ready>>required152>>id152>>wanted152>>std::ws"),
        ('ensure(sha(encoded())==planned,"plan hash mismatch");', 'planned=sha(encoded());'),
        ('ensure(sha(encoded())==settled,"first settlement mismatch");', 'settled=sha(encoded());'),
    ):
        assert seat.count(a) == 1
        seat = seat.replace(a,b)
    for name,text in [("read152.cpp",search),("orders152.cpp",seat)]:
        (out/name).open("x",encoding="utf8",newline="\n").write(text)


def request(source_dir, turns, directory, check):
    base = {k:(h, ready, p) for k,h,ready,_,_,p in source(source_dir)}
    old, _ = read(turns,source_dir)
    requested = []
    for k, *r in table(directory / "members.tsv"):
        a, b, uid, _, _, info, winner, *_ = map(int,r)
        assert old[k]["N"][0].choice == winner
        for i in (a,b):
            if i != winner and not check:
                requested.append((k,i))
    # A single prior winner confirms the conditional entry against the prior
    # full-turn state. The other controls reuse the existing records.
    if check:
        requested = [("r66_4",10)]
    else:
        requested.extend([("cycle2step405",i) for i in (1,4,7)])
    ids = {}
    for row in table(source_dir / "96/detail.tsv"):
        t = row[0]
        if t == "I":
            key = row[1]
        elif t == "R" and row[3:5] == ["1","0"]:
            ids[key,int(row[1])] = row[18]
    for k, i in requested:
        h, ready, p = base[k]
        key = k + "@" + str(i)
        yield [key,h,ready,str(old[k]["N"][0].info),str(i),ids[k,i],p]


def run(out, assets, source_dir, turns, directory, check):
    rows = list(request(source_dir,turns,directory,check))
    assert len({r[0] for r in rows}) == len(rows)
    dest = out / ("control" if check else "variants")
    save = dest / "saves"
    save.mkdir(parents=True)
    with (dest / "events.tsv").open("xb") as f:
        data = "".join("\t".join(r)+"\n" for r in rows).encode()
        subprocess.run([out / "witness.exe",assets,save],input=data,stdout=f,timeout=1500,check=True)
    done = [r for r in table(dest / "events.tsv") if r[0]=="F"]
    assert len(done) == len(rows)
    for (key,h,*rest), row in zip(rows,done):
        assert key==row[1] and sha(Path(rest[-1]))==h and sha(save/(row[-2]+".ew4save"))==row[-2]
    print("completed",len(done),sha(dest/"events.tsv"))
    if check:
        actual, _ = read(turns,source_dir)
        first = actual["r66_4"]
        assert [first["F"][0].digest,first["F"][0].first]==done[0][-2:]
        assert first["F"][0].rng==done[0][-3]
        print("binding replay matches original first settlement, closing state and streams")


if __name__ == "__main__":
    if sys.argv[1]=="build":
        create(*map(Path,sys.argv[2:]))
    else:
        run(*map(Path,sys.argv[2:]),sys.argv[1]=="control")
