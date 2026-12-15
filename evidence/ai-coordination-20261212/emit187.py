"""Share matched plan and response summaries without individual game states."""
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from run187 import *
from hashlib import sha256

def stamp(t):
    return sha256(json.dumps(t,separators=(",",":")).encode()).hexdigest()

def summarize(g):
    root=g["I"][0]
    code=g["F"][0].digest
    post=window[code]
    final=post["F"][0]
    direct=[x for x in post["A"] if x.seat!=root.seat and x.other==root.seat and x.command in(3,10)]
    focus=[x for x in post["A"] if x.src==5057 or x.dst==5057] if root.source==orig[uk][0]else []
    names=sorted({(x.seat,x.name)for x in post["B"]})
    return dict(
        source=root.source[:16],actor=[root.nation,root.round,root.seat,root.delegated],
        plan=g["N"][0][7:11],comparison=[post[t][0][1:5]for t in "IE"],directives=[d[2:13]for d in g["D"]],
        assigned=[x[2:]for x in g["R"]],after=[x[2:]for x in g["Y"]],
        cash=[x[2:]for x in g["B"]],balances=[x[1:]for x in g["L"]],
        submitted=[[y.sector,y.mission,y.target,y.uid,y.role,y.outcome,y.command,y.src,y.dst,y.card,y.sourceuid]
                   for y in g["P"]if y.command>=0],
        action=[x[2:]for x in g["A"]],settled=[g[t][0].digest for t in "HJF"],
        random=[g[t][0].rng for t in "IHJF"]+[post[t][0].rng for t in "IE"],
        end=final[1:],countries=names,next=[x[1:]for x in post["N"]],
        attacks=[x[1:]for x in direct],site=[x[1:]for x in focus],
        plans=stamp([x[1:]for x in post["N"]]),
        commands=stamp([(x.turn,x.seat,x.command,x.src,x.dst,x.card,x.uid)for x in post["A"]]),
        outcomes=stamp([x[1:]for x in post["A"]]))
def result():
    policies={}
    lookup={}
    cases=[]
    def unique(k,slot,g):
        group=(k,slot)
        value=summarize(g)
        if group not in lookup:
            lookup[group]=len(lookup)
            policies[group]=value
        assert policies[group]==value
        return lookup[group]
    for z,g in data.items():
        v,k,m,t=z
        _,cost,slots=spec[z]
        key=best(slots)
        cases.append([v,names.index(k),m,t,cost,key,unique(k,key,g)])
    original=unique(uk,7,ref)
    assert len(policies)==len(window)
    return dict(cases=cases,stored=original,paths=list(policies.values()))

if __name__=="__main__":
    r=result()
    with (area/'public'/'handoffs187.json').open("x",encoding="ascii",newline="\n")as f:
        print(json.dumps(r,separators=(",",":")),file=f)
    print("turns",len(r['cases']),len(r['paths']))
