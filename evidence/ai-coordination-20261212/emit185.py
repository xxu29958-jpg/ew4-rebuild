"""Project only budget, plans and command evidence. Saved board states remain private."""
from pathlib import Path
import sys,json,hashlib
from collections import Counter
sys.path.insert(0,str(Path(__file__).resolve().parent))
from exact185 import (out,inputs,updated,first,exact,after,controls,used,hits,work,ct,incorrect,entries,
                      scope,changed,diff,sha,collect,validate,seats)
from load184 import records
from home185 import pairs,next_states,order,wanted
from direct185 import universe
from meter185 import times,cases,off
public=out/'public'
def save(name,thing):
    with (public/(name+'.json')).open('x',encoding='ascii',newline='\n')as f:
        print(json.dumps(thing,separators=(',',':')),file=f)
def mark(thing):
    return hashlib.sha256(json.dumps(thing,separators=(',',':')).encode()).hexdigest()
def brief(v):
    rows=[r for r in v.events if r[0]=='V']
    return [*map(int,v.brief[14:20]),v.stats["excluded"],sorted(seats(v)),len(rows),
            sum(r[3]=='4'for r in rows),sum(r[4]=='1'for r in rows)]
def branches(v):
    return [list(map(int,r[1:]))for r in v.events if r[0]=='V']
def only(v):
    return [[int(c[i])for i in (1,6,7,10,11,12,13,14)]for c in v.candidates if c[3]=='1']
def proof(k):
    a,b=updated[k],after[k]
    assert a.brief[21:26]==b.brief[21:26] and a.pool==b.pool and a.directives==b.directives
    assert seats(a)==seats(b)
    return [a.brief[1][:16],int(a.meta[7]),int(k in scope),int(k in first),int(k in exact),int(k in universe),
            int(k in diff),int(k in changed),int(a.brief[27]!=b.brief[27]),mark(a.brief[21:26]),mark(a.pool),brief(a),brief(b)]
def stats_delta(k):
    a,b=pairs[k]
    p,r=next_states[k]
    assert all(a[z]==b[z]for z in 'ILOPBRYA')
    assert p["A"]==r["A"] and p["N"]==r["N"] and p["E"][0].rng==r["E"][0].rng
    assert all(x["F"][0].why=='player'for x in (p,r))
    assert all(len(x['D'])==len(a['D']) for x in (a,b))
    fields=('priority','gold','ind')
    da,db=[[[x.sector,x.mission,x.target,x.count,*[getattr(x,f)for f in fields]]for x in g['D']]for g in (a,b)]
    assert all(u[:4]==v[:4]for u,v in zip(da,db,strict=True))
    summaries=[g['N'][0]for g in (a,b)]
    start=a['I'][0]
    return dict(nation=start.nation,turn=start.round,seat=start.seat,
                cached=int(k not in wanted),headers=[[v.choice,v.front,v.mission,v.target]for v in summaries],
                proposals=[only(updated[k]),only(after[k])],directives=[da,db],
                allocations=[x[2:]for x in a["B"]],limits=[x[2:]for x in a["L"]],
                moves=[[u.sector,u.uid,u.target,u.tile,v.tile,u.distance,v.distance,v.progress]
                       for u,v in zip(a['R'],a['Y'],strict=True)],
                actions=[x[2:]for x in a["A"]],execution=mark([x[2:]for x in a['P']]),
                observed=[p['F'][0].why,len(p['A']),len(p['N']),mark(p['A']),mark(p['N']),*r['E'][0][1:]],
                attacked=[x[1:]for x in p["A"]if x.command in(3,10)and x.other==start.seat])
keys=list(updated)
ids={k:i for i,k in enumerate(keys)}
assert len(ids)==len({v.brief[1][:16]for v in updated.values()})
assert not incorrect and ct['orig']==ct['paid']+ct['saved']and not ct['values'] and not ct['missing']
target=[k for k in first if k in used and updated[k].meta[7]=='1']
later=collect(out/'later',target,None)
validate(later)
def shifts(k):
    u=updated[k]
    def cost(z):return [*map(int,z.brief[14:20]),sorted(seats(z))]
    return [ids[k],cost(first[k]),cost(later[k])]
def accounting(k):
    x,y=entries(updated[k]),entries(after[k])
    assert x.keys()==y.keys()==work[k].keys()
    for key,(paid,s,reg,opt)in work[k].items():
        g,score,done=x[key]
        assert y[key]==(g-s,score,done)
        yield [ids[k],*key,g,g-s,s,score,done,reg,opt,int(updated[k].meta[9])]
def lookup(rows):
    return [[ids[k],*info]for k,*info in rows]
def common(k):
    u,v=updated[k],after[k]
    left,right=[{(e[2],e[3]):e[8] for e in z.events if e[:2]==["E","4"] and int(e[3])<z.stats['ply4']}for z in (u,v)]
    assert all(right.get(i)==t for i,t in left.items())
    return [ids[k],len(left),len(right),mark(sorted(left.items()))]
result=dict(rows=[proof(k)for k in keys],credits=[e for k in target for e in accounting(k)],
            held=[common(k)for k in keys if updated[k].meta[7]=='1'],
            alternatives=[shifts(k)for k in target],hits=lookup(hits),trial_hits=lookup(records),
            trees=[[ids[k],branches(updated[k]),branches(after[k])]for k in keys if updated[k].meta[7]=='0'],
            observations=[[ids[k],stats_delta(k)]for k in order],
            timing=dict(ids=[ids[k]for k in cases],times=times,
                        closed=[[x[1][:16],int(x[14]),mark(x[:28])]for x in off]))
save("admission185",result)
print(len(result["credits"]),sum(x[1]for x in result["held"]),sum(x[2]for x in result["held"]))
