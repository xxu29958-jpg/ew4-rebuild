"""Small event projections with complete local and follow-up commands."""
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from turns189 import *

def branch(g,p):
    a,=g["I"]
    return dict(source=a.source[:16],nation=a.nation,owner=a.seat,turn=a.round,
                plan=g["N"][0][6:11],active=[r[2:]for r in g["O"]],
                orders=[r[2:13]for r in g["D"]],assigned=[r[2:]for r in g["R"]],
                intents=[[r.sector,r.mission,r.target,r.role,r.command,r.src,r.dst,r.card,r.sourceuid]
                         for r in g["P"] if r.command>=0],
                action=[r[2:]for r in g["A"]],cash=[r[2:]for r in g["B"]],
                settled=[g[t][0].digest for t in "HJF"],
                streams=[g[t][0].rng for t in "IHJF"]+[p[t][0].rng for t in "IE"],
                compare=[p[t][0][1:5]for t in "IE"],
                actors=[(r.turn,r.seat,r.name)for r in p["B"]],
                later=[r[1:]for r in p["N"]],results=[r[1:]for r in p["A"]],
                end=p["F"][0][1:])
if __name__=="__main__":
    with (out/'public'/'siam189.json').open('x',encoding="ascii",newline="\n")as f:
        print(json.dumps([[j,*(branch(g,p)for g,p in two)]for j,two in arms.items()],separators=(",",":")),file=f)
