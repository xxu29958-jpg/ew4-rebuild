"""Check paid responses, including attempts hidden by a different binding."""
from pathlib import Path
from collections import Counter
import sys
root,b,o,r,q,pre,folder,prior,named=map(Path,sys.argv[1:10])
sys.path[:0]=[str(root),str(root.parents[1]/"tools")]
from run171 import reference
from start145 import run,sha
from run145 import load
from audit145 import check_arm
from contextlib import redirect_stdout
import io
with redirect_stdout(io.StringIO()):active,plans,index=reference(b,o,r,q,pre,folder,prior,named)

from state147 import read
previous,gates=read(Path(sys.argv[10]),b)
recent,_=read(q/'follow',q/'follow')
live=previous|recent
if not __debug__:
    raise RuntimeError("enable checks")

out=Path(sys.argv[11])
seen=[h for h,z in active.items() if
      any(c[15]=='restore_link' or c[17]=='cut_supply' for c in z.candidates)
      or any(s.interrupted for s in live[h]['S'])]
keys=[h for h,z in active.items() if h in seen or any(int(c[9]) for c in z.candidates) or z.stats["incomplete"]]
assert len(seen)==90 and len(keys)==373
ref={h:active[h].brief for h in keys}
logfile=out/'96/detail.tsv.cuts'
seal=out/'96/link.sha256'
if len(sys.argv)>12 and not (out/"96").exists():
    run(out,Path(sys.argv[12]),"96",out/"build/probe.exe",96,0,[[h,ref[h][1],index[h]] for h in keys])
    with seal.open("x") as f:
        f.write(sha(logfile))
assert seal.read_text()==sha(logfile)
observed=load(out,"96",keys,ref,96,0)
from projection167 import projections
for h,z in observed.items():
    z.projections=projections(z,plans[h])
check_arm(observed)
for h,z in observed.items():
    a=active[h]
    assert z.brief[:-2]==a.brief[:-2] and z.candidates==a.candidates and z.events==a.events, h

def unpack(line):
    h,seq,sector,bayes,rx,*data=line.split()
    own,foe,pool,stored,amount=map(int,data[1:6])
    line_count=int(data[0])
    original,ok,offered,tree,initial,base,result,best,nodes=map(int,data[6:])
    assert h in observed and bayes=='1' and int(seq)>0
    assert 0<=amount<=stored<=pool
    assert ok==(own+pool>=foe//2) and (not best or offered)
    return (h,int(seq),int(sector),rx,line_count,own,foe,pool,stored,amount,
            original,ok,offered,tree,initial,base,result,best,nodes)

rows=list(map(unpack,logfile.read_text().splitlines()))
if __name__=="__main__":
    for label,scope in [("initial",seen),("including unbound",keys)]:
        items=[r for r in rows if r[0] in scope]
        print(label,len(scope),len(items),len({r[0] for r in items}))
        print(Counter((r[11],r[12],r[13],r[5]>=r[6]//2) for r in items))
