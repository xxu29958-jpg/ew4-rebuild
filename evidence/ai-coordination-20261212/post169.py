"""Use existing first-turn states; stop on handoff. Do not run any new campaign."""
from pathlib import Path
import sys
if __name__=="__main__":
    here=Path(sys.argv.pop(1))
    sys.path[:0]=[str(Path(__file__).resolve().parent), str(here), str(here.parents[1]/"tools")]
from run169 import read
from part164 import subset
from run147 import run
from start145 import table
from state147 import sha
import window164
from results152 import reduce,command


def follow(b,o,r,q,folder,earlier,assets=None):
    cuts,_,base,plans,shadow,_=read(b,o,r,q,folder)
    changed = [k for k in cuts if base[k].chosen != shadow[k].chosen]
    assert len(changed)==3
    archive = window164.read(earlier,b)[0]
    funding = window164.read(q/"follow",q/"follow")[0]
    fresh = []
    for k in changed:
        start = archive[k]["J"][0].digest
        if start == shadow[k].brief[27]:
            assert funding[k]["J"][0].digest == base[k].brief[27]
        else:
            assert start == base[k].brief[27]
            fresh.append(k)
    assert len(fresh)==2
    target = folder/"follow"
    if assets and not (target/"turns-0").exists():
        if not target.exists():
            with (folder/"inputs.txt").open("x",encoding="utf8",newline="\n") as f:
                f.writelines("\t".join(row)+"\n" for row in table(b/"inputs.txt") if row[0] in fresh)
            subset(folder,fresh)
        run(target,assets,target,folder/"country.exe")
    # Cases from the earlier one-factor study already have a common continuation.
    for i,(rows,state) in enumerate(window164.schedule(b,q,earlier)):
        k=rows[0][0]
        if k not in changed or k in fresh:
            continue
        response=window164.responses(q,i,rows)
        for a,z in zip(state, (shadow[k],base[k]),strict=True):
            assert a["J"][0].digest==z.brief[27] and a["N"][0].choice==int(z.summary[6])
        yield k,rows[::-1],state[::-1],response[::-1],True
    for rows,state,response in window164.cases(b,folder,earlier,assets):
        k=rows[0][0]
        assert k in fresh
        yield k,rows,state,response,False


if __name__=="__main__":
    for k,rows,pair,replies,archived in follow(*map(Path,sys.argv[1:])):
        z=reduce(rows,pair,replies)
        print(k,archived,[(len(x["A"]),len(y["A"]),y["F"][0].why) for x,y in zip(pair,replies)])
