"""Use the same ordered portfolios, original saves and charged cap. No new game."""
from pathlib import Path
import sys
import io
from collections import Counter
from contextlib import redirect_stdout

here,out=map(Path,(sys.argv[1],sys.argv[13]))
assets=Path(sys.argv[14]) if len(sys.argv)>14 else None
sys.path.insert(0,str(here))
prior=sys.argv
sys.argv=prior[:13]
with redirect_stdout(io.StringIO()):
    import traces176 as prev
    from traces176 import starts,combo,index,plans,same,trial,sha
sys.argv=prior
active=starts|combo

# A repeated miss can first matter only if the search previously
# paid for an actual follow-up enumeration or attempted a final panel.
scope={k for k,z in active.items() if z.brief[18]!="0" or z.stats["incomplete"] or
       any(e[0]=="V" and int(e[7]) for e in z.events)}
controls=set(sorted(active.keys()-scope)[:7])
prev.assets=assets
arm=trial(out,scope|controls)
source=out/"96"
rec=source/'detail.tsv.cuts'
if assets and not (source/"proof").exists():
    with (source/"proof").open("x") as f:
        f.write(sha(rec))
assert (source/'proof').read_text()==sha(rec)
record=[]
for s in rec.read_text().splitlines():
    key,*info=s.split()
    seq,at,tile,request,paid,cap=map(int,info)
    assert key in scope and seq>0 and at>=0 and 0<=request<4 and 0<=paid<=cap<=96
    record.append((key,seq,at,tile,request,paid,cap))
used={r[0]for r in record}
diff={h for h,z in arm.items() if not same(active[h],z)}
assert diff<=used and used<=scope
changed={h for h in diff if arm[h].chosen!=active[h].chosen}
if __name__=="__main__":
    print('affected,control,hits,paid,changed,choice',len(scope),len(controls),len(record),len(used),len(diff),len(changed))
    print('switches',[(k,active[k].brief[19],arm[k].brief[19])for k in sorted(changed)][:24])
    print('commands',[(k,active[k].brief[21],arm[k].brief[21])for k in sorted(diff)if active[k].brief[21]!=arm[k].brief[21]][:4])
