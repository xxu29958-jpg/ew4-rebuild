"""Project authoritative command and result traces. Retain historical follow-up versions separately."""
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from run191 import *

local=[]
follow=[]
for (j,i),(y,folder)in sorted(records.items()):
    a=y["I"][0]
    local.append(dict(id=j,slot=i,who=a.nation,seat=a.seat,turn=a.round,source=a.source[:16],
        recorded=i==panels[j][1],national=y["N"][0][7:11],before=[r[2:]for r in y["O"]],
        orders=[r[2:13]for r in y["D"]],assigned=[r[2:]for r in y["R"]],result=[r[2:]for r in y["Y"]],
        resources=[r[2:]for r in y["B"]],events=[r[2:]for r in y["A"]],
        plan=[[r.sector,r.mission,r.target,r.uid,r.home,r.role,r.planner,r.outcome,r.command,
               r.src,r.dst,r.card,r.sourceuid]for r in y["P"]if r.command>=0],
        states=[y[t][0].digest for t in "HJF"],rng=[y[t][0].rng for t in "IHJF"]))
for (j,policy),rows in sorted(windows.items()):
    for i,p in rows.items():
        follow.append(dict(id=j,slot=i,policy=policy,from_digest=refs[j,i][-2],
            actors=[(r.turn,r.seat,r.name)for r in p["B"]],decisions=[r[1:]for r in p["N"]],
            events=[r[1:]for r in p["A"]],end=p["F"][0][1:],
            rng=[p[t][0].rng for t in "IE"]))
if __name__=="__main__":
    with (dest/"public/choices191.json").open("x",encoding="ascii",newline="\n")as f:
        print(json.dumps(dict(local=local,follow=follow),separators=(",",":")),file=f)
    print(len(local),len(follow))
