"""Replay only affected commitments to the next authority boundary."""
from paths178 import *
from run173 import live,recent,q
from run147 import run
from part164 import subset
from state147 import read
from window164 import play
from results152 import responses

order=[h for h in arm if h in changed]
assert len(order)==7 and 'cycle2step265' not in order
follow=out/"follow"
if assets:
    if not (out/"inputs.txt").exists():
        with (out/"inputs.txt").open("x",encoding="utf8",newline="\n") as f:
            for key in order:
                print(key,arm[key].brief[1],index[key],sep="\t",file=f)
    if not follow.exists():
        subset(out,changed)
    if not (follow/"turns-0").exists():
        run(follow,assets,follow,out/"country.exe")
new=read(follow,follow)[0]
assert set(new)==changed
for k in order:
    for z,g in [(active[k],live[k]),(arm[k],new[k])]:
        assert g["N"][0].choice==int(z.brief[19]) and g["J"][0].digest==z.brief[27]
    assert new[k]["I"]==live[k]["I"]


def check_successors(i,key):
    a,b=live[key],new[key]
    start=a["I"][0]
    site=a["N"][0].target
    assignments=[{r.uid:(r.sector,r.target,r.departure) for r in x["R"]}for x in (a,b)]
    uid=min((j for j in set(assignments[0])|set(assignments[1]) if assignments[0].get(j)!=assignments[1].get(j)),default=0)
    inputs=[]
    for g,home in [(a,(q/"follow" if key in recent else Path(sys.argv[10]))),(b,follow)]:
        digest=g["F"][0].digest
        save=home/"states"/(digest+".ew4save")
        assert sha(save)==digest
        inputs.append((key,g["N"][0].choice,start.seat,start.round,uid,site,digest,save))
    return play(out,assets,i,inputs) if assets else responses(out,i,inputs)

after={}
for i,key in enumerate(order):
    after[key]=check_successors(i,key)
    a,b=live[key],new[key]
    p,r=after[key]
    print(key,[x["F"][0].why for x in (p,r)],len(a["A"]),len(p["A"]),
          a["A"]==b["A"],p["A"]==r["A"],p["N"]==r["N"],r["E"][0][1:6],flush=True)
