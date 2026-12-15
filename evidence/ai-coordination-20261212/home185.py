"""Follow the changed commitments to the next player. Reuse an exact first state, never just a matching slot."""
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from exact185 import changed,inputs,updated,after,assets,art,out,sha,index
from run173 import live,recent,q
from run147 import run
from part164 import subset
from state147 import read
from window164 import play
from results152 import responses
from collections import Counter

earlier=Path(inputs[13])/'follow'
extra,_=read(earlier,earlier)
follow=art/"follow"
order=[h for h in after if h in changed]
def identify(k,v):
    for data,where in [(extra,earlier),(live,q/'follow' if k in recent else Path(inputs[10]))]:
        if k not in data:continue
        g=data[k]
        if g['I'][0].source==v.brief[1] and g['J'][0].digest==v.brief[27]:
            assert g['N'][0].choice==int(v.brief[19])
            return g,where
def need(k):return not identify(k,after[k])
wanted={k for k in order if need(k)}
assert len(wanted)==3 and all(identify(k,updated[k])for k in order)
if assets:
    if not (art/"inputs.txt").exists():
        with (art/"inputs.txt").open("x",encoding="utf8",newline="\n") as f:
            for k in after:
                if k in wanted:print(k,after[k].brief[1],index[k],sep="\t",file=f)
    if not follow.exists():
        subset(art,wanted)
    if not (follow/"turns-0").exists():
        run(follow,assets,follow,art/"country.exe")
fresh=read(follow,follow)[0]
assert set(fresh)==wanted
pairs={}
next_states={}
for i,k in enumerate(order):
    a=identify(k,updated[k])
    b=(fresh[k],follow) if k in wanted else identify(k,after[k])
    start=a[0]["I"][0]
    assert start==b[0]["I"][0]
    site=a[0]["N"][0].target
    assignments=[{r.uid:(r.sector,r.target,r.departure)for r in x["R"]}for x,y in (a,b)]
    uid=min((j for j in set(assignments[0])|set(assignments[1]) if assignments[0].get(j)!=assignments[1].get(j)),default=0)
    rows=[]
    for z,(g,loc) in zip((updated[k],after[k]),(a,b),strict=True):
        assert g["J"][0].digest==z.brief[27] and g["N"][0].choice==int(z.brief[19])
        assert all(t.ok for t in g["A"]) and g["F"][0].rejected==0
        digest=g["F"][0].digest
        save=loc/"states"/(digest+".ew4save")
        assert sha(save)==digest
        rows.append((k,g["N"][0].choice,start.seat,start.round,uid,site,digest,save))
    pairs[k]=(a[0],b[0])
    # Both sides now face the same new response policy. The prior receipts
    # used a different binary, even for physically identical starting states.
    dest=out/"response"
    p,r=play(dest,assets,i,rows)if assets else responses(dest,i,rows)
    for (g,loc),h in zip((a,b),(p,r),strict=True):
        assert h["F"][0].why=="player" and g["F"][0].rng==h["I"][0].rng
        assert all(t.seat!=start.seat for t in h["B"])
    next_states[k]=p,r
    if __name__=="__main__":
        print(i,start.nation,len(a[0]['A']),len(b[0]['A']),len(p['A']),len(r['A']),
              a[0]["A"]==b[0]["A"],p["A"]==r["A"],p["N"]==r["N"],r["E"][0][1:6],flush=True)
