"""Record same-forecast comparisons. Emit one common response only after full equality."""
from pathlib import Path
import sys,subprocess,json,hashlib
sys.path.insert(0,str(Path(__file__).resolve().parent))
from follow195 import *

def measure():
    exe=dest/"compare.exe"
    event=dest/"foot.tsv"
    receipt=dest/"foot.ok"
    items=[]
    for j,(a,b)in duos.items():
        x=refs[j,a];y=refs[j,b]
        items.append((j,x[2],x[-2],y[-2],x[-1],y[-1]))
    if assets and not event.exists():
        payload="".join("\t".join(map(str,x))+"\n"for x in items)
        with event.open("xb")as out:
            subprocess.run([exe,assets],input=payload.encode(),stdout=out,check=True,timeout=45)
        with receipt.open("x")as f:print(sha(exe),sha(event),file=f)
    assert receipt.read_text().split()==[sha(exe),sha(event)]
    rows=[list(map(int,r))for r in table(event)]
    assert [t[0]for t in rows]==list(duos)
    return rows

def aliases():
    same=[]
    for k,links in pairs.items():
        v=current[k]
        if v.meta[7]!='1':continue
        order=[int(e[2])for e in v.events if e[:2]==["E","0"]]
        for (i,b),ok in links.items():
            if not ok:continue
            a,c=v.candidates[i],v.candidates[b]
            assert plans[k][i][0]==plans[k][b][0]
            obj=plans[k][i][0]
            assert a[10]==c[10]
            same.append([sequence.index(k),i,b,int(a[8]),int(c[8]),order.index(i),order.index(b),
                         str(obj.weight),obj.adjustment,int(a[14]),int(c[14]),
                         int(v.candidates[int(v.brief[19])][14])])
    return same

local=[]
follow=[]
for (j,i),(y,folder)in sorted(records.items()):
    a=y["I"][0]
    local.append(dict(id=j,slot=i,who=a.nation,seat=a.seat,turn=a.round,source=a.source[:16],
        recorded=i==int(current[sequence[j]].brief[19]),identity=authorities[j,i],national=y["N"][0][7:11],before=[r[2:]for r in y["O"]],
        orders=[r[2:13]for r in y["D"]],assigned=[r[2:]for r in y["R"]],result=[r[2:]for r in y["Y"]],
        resources=[r[2:]for r in y["B"]],events=[r[2:]for r in y["A"]],
        plan=[[r.sector,r.mission,r.target,r.uid,r.home,r.role,r.planner,r.outcome,r.command,
               r.src,r.dst,r.card,r.sourceuid]for r in y["P"]if r.command>=0],
        states=[y[t][0].digest for t in "HJF"],rng=[y[t][0].rng for t in "IHJF"]))
def stamp(v):
    return hashlib.sha256(json.dumps(v,separators=(",",":")).encode()).hexdigest()

for (j,policy),rows in sorted(windows.items()):
    a,b=rows.values()
    assert a["B"]==b["B"] and a["N"]==b["N"] and a["A"]==b["A"]
    assert a["P"]==b["P"] and a["M"]==b["M"]
    assert a["F"][0][1:-1]==b["F"][0][1:-1]and a["F"][0].why=="player"
    assert all(a[t][0].rng==b[t][0].rng for t in "IE")
    marks=[]
    for i,p in rows.items():
        marks.append([i,refs[j,i][-2],p["F"][0].digest,p["I"][0][1:5],p["E"][0][1:5],
                      stamp([[r[1:]for r in p[t]]for t in "NA"])])
    follow.append(dict(id=j,policy=policy,arms=marks,
        actors=[(r.turn,r.seat,r.name)for r in a["B"]],decisions=[r[1:]for r in a["N"]],
        events=[r[1:]for r in a["A"]],end=a["F"][0][1:-1],
        rng=[a[t][0].rng for t in "IE"]))
if __name__=="__main__":
    foot=measure()
    info=dict(duos=sorted(duos.items()),local=local,follow=follow,foot=foot,aliases=aliases())
    with (dest/"public/commitments195.json").open("x",encoding="ascii",newline="\n")as f:
        print(json.dumps(info,separators=(",",":")),file=f)
    print(len(local),len(follow),Counter(tuple(s[1:4])for s in foot))
    print([s for s in foot if len(s)>4])
