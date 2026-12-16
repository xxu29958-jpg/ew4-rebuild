"""Rebuild an intervention ledger from pre-recorded local evidence."""
from collections import Counter
import json
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("Enable checks")
sys.path.insert(0,str(Path(__file__).resolve().parent))
import audit253 as mod

x=Path(sys.argv[1]).resolve()
rhs=x.parent/'rights254'
prev=x.parent/'refresh253'
base=mod.load_run(prev/'opening3.tsv')
real=mod.load_run(rhs/'trial.tsv')
cases=json.loads((prev/'cases.json').read_text('utf8'))
active={k for k,t in base.items() if t['Q'][15] or mod.controls(t)!=mod.controls(real.get(k,t))}

def pairs(file):
 samples=[];skip=[]
 for line in file.read_text().splitlines(True):
  tokens=line.split();tag=tokens[0]
  if tag=='B':k=tokens[1]
  if tag=='X':
   assert len(tokens)==26
   old=list(map(int,tokens[1:-2]))+list(map(float,tokens[-2:]))
  elif tag=='Y':samples.append((k,*old,*map(int,tokens[1:])))
  else:skip.append(line)
 class Clean:
  def read_text(self,**kwargs):return ''.join(skip)
 return samples,mod.load_run(Clean())
zeta=[ 'key','seat','sector','mission','line','ordered','key_tile','attack','protect','age','stalled','dest','uid','src','eta','owner','enemy','type','lines','strength','other','ground','distance','value','take','retain','post','prior','after','full','spent']
t0,log0=pairs(x/'start.tsv')
assert all(mod.controls(d)==mod.controls(real[k])for k,d in log0.items())

def projection(rows):
    return dict(states=len({v[0] for v in rows}), calls=len(rows),
                unbound=sum(v[7]!=v[11] for v in rows),
                same=sum(v[7]==v[11] and v[4]==0 for v in rows),
                different=sum(v[7]==v[11] and v[4]!=0 for v in rows),
                stationary=sum(v[11]==v[13] for v in rows),
                deltas=dict(Counter(v[28]-v[26] for v in rows)),
                improved=sum(v[28]>v[27] for v in rows),
                unbound_delta=dict(Counter(v[28]-v[26] for v in rows if v[7]!=v[11])))


def comparison(left,right):
    source={k:left[k] for k in right}
    def bindings(seq):
        return sum("counter_push" in v["A"].get(v["R"][5],"") for v in seq.values())
    def gap(a,b):
        return int(b.split()[9])-int(a.split()[9])
    return dict(before=mod.project(source),after=mod.project(right),result=mod.summarize(source,right,right),
                score=dict(Counter(gap(left[k]["A"][i],v) for k,t in right.items() for i,v in t["A"].items())),
                bindings=[bindings(source),bindings(right)])


def main():
    receipts={f:mod.bill(x/(f+".tsv"))for f in (
        "start","bit1","bit2","bit3","native","prior","prior-control","prior-route",
        "ready","other-replicate","other-current","checkpoint","checkpoint-new")}
    assert log0.keys()==active
    assert all(mod.sha(Path(cases[k]["path"]))==cases[k]["sha"] for k in active)
    assert all(v[29]==0 for v in t0)
    controls=[pairs(x/f"bit{i}.tsv")for i in (1,2,3)]
    native=mod.load_run(x/"native.tsv")
    assert native.keys()==log0.keys()==controls[2][1].keys()
    for i,(rows,data) in enumerate(controls,1):
        expected=([v for v in t0 if (v[7]!=v[11])==(i==1)] if i<3 else t0)
        assert [v[:28]+v[29:]for v in expected]==[v[:28]+v[29:]for v in rows]
        assert all(v[28]==v[26]for v in rows)
        assert all(mod.controls(t)==mod.controls(native[k]) for k,t in data.items())
    assert all(v[11]==v[13] and v[7]==-1 and v[15]==v[1] for v in t0 if v[7]!=v[11])
    assert all(v[3]==v[4]==0 for v in t0 if v[7]==v[11])

    unseen=json.loads((x/"fresh.json").read_text())
    assert not {v["sha"]for v in unseen.values()} & {v["sha"]for v in cases.values()}
    assert all(mod.sha(Path(t["path"]))==t["sha"]for t in unseen.values())
    checks=dict((row[0],row[1:])for row in map(str.split,(x/"ready.tsv").read_text().splitlines()))
    assert all(row[3:8]==["1","0","0","0","0"]for row in checks.values())
    events,m0=pairs(x/"other-replicate.tsv")
    m1=mod.load_run(x/"other-current.tsv")
    assert checks.keys()==m0.keys()==m1.keys()==unseen.keys()
    assert (x/"other-replicate.tsv").read_bytes()==(x/"other-current.tsv").read_bytes()
    assert not {tuple(t["B"])for t in m0.values()} & {tuple(t["B"])for t in base.values()}

    old,r0=pairs(x/"prior.tsv")
    removed,r1=pairs(x/"prior-control.tsv")
    assert all(mod.controls(base[k])==mod.controls(t)for k,t in r0.items())
    assert r0.keys()==r1.keys()=={k for k,v in base.items() if v["Q"][19]}
    assert len(old)==len(removed)==1 and old[0][:28]==removed[0][:28] and removed[0][26]==removed[0][28]
    routes=[list(map(int,l.split()[1:])) for l in (x/"prior-route.tsv").read_text().splitlines()]
    for t,dest in zip(routes,(old[0][11],old[0][7]),strict=True):
        assert t[1:5]==[old[0][1],old[0][13],dest,old[0][12]]
    assert routes[0][-2]==old[0][14]
    h=mod.load_run(rhs/"corrected.tsv")
    hits,held=pairs(x/"checkpoint.tsv")
    actual=mod.load_run(x/"checkpoint-new.tsv")
    assert actual.keys()==held.keys()=={k for k,t in h.items() if any("counter_push" in v for v in t["A"].values())}
    assert all(mod.controls(h[k])==mod.controls(t) for k,t in held.items())
    aliases=dict(map(str.split,(prev/"unique.tsv").read_text().splitlines()))
    out=dict(receipts=receipts,opening=projection(t0),revised=projection(controls[2][0]),
             distinct=len({aliases[k] for k in active}),
             info=len({tuple(log0[v[0]]["R"][:3])for v in t0}),
             split=[comparison(log0,v) for rows,v in controls],native=comparison(log0,native),
             unseen=dict(states=comparison(m0,m1),exposure=projection(events)),
             checkpoint=dict(states=comparison(held,actual),exposure=projection(hits)),
             prior=dict(routes=routes,states=comparison(r0,r1),exposure=projection(old)))
    print(json.dumps(out,sort_keys=True,indent=1))


if __name__=="__main__":
    main()
