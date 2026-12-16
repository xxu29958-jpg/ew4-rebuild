"""Join a local forecast to the same member's next actual opportunity.
No mutating follow-up and no looking ahead to the next matching success.
"""
from collections import Counter,defaultdict,namedtuple
from pathlib import Path
import json
import sys
if not __debug__:raise RuntimeError('enable assertions')
sys.path.insert(0,str(Path(__file__).resolve().parent))
import audit256 as verify
from audit259 import bill,sha

record={name:namedtuple(name,fields) for name,fields in dict(
    N="step calls shallow repeat copies rejects acted degraded dead moved panic zero reply future",
    Y="step slot actor phase at panic zero side via target follow surge before defender waypoint",
    X="step origin actor gate present original",
    Z="step queries nodes attacks").items()}


def append(cells):
    out=defaultdict(list)
    for k in cells:
        out[k.step].append(k)
    assert len(cells)==sum(map(len,out.values()))
    return out


class Experiments:
    def __init__(self,p):self.p=p
    def __truediv__(self,name):
        assert name=="pairs"
        return self.p


def load(root,label,base=None,place="paid"):
    root=Path(root)
    folder=root/place
    pair=root.parent/"sites261/live" if base is None else Path(base)
    path=folder/(label+".tsv")
    x=verify.load(Experiments(pair),path)
    receipt=folder/(label+'.audit')
    proof=json.loads((folder/(label+'.proof')).read_text("utf8"))
    assert proof['log']==sha(path) and proof['details']==sha(receipt)
    assert proof['origin']==sha(pair/label/"initial.ew4save") and proof['target']==sha(pair/label/"final.ew4save")
    kinds=defaultdict(list)
    collision=[]
    for line in receipt.read_text("utf8").splitlines():
        k,*raw=line.split()
        if k=='J':
            collision.append(list(map(int,raw)))
            continue
        kinds[k].append(record[k](*map(int,raw)))
    n={a.step:a for a in kinds["N"]}
    y=append(kinds["Y"])
    q={(a.origin,a.actor):a for a in kinds["X"]}
    z={a.step:a for a in kinds["Z"]}
    assert len(kinds['N'])==len(n)and len(kinds['Z'])==len(z) and len(q)==len(kinds['X'])
    assert n.keys()==y.keys()==x.events["G"].keys()
    x.collision=collision
    return x,n,y,q,z,proof


def code(y,g):
    if not g.kind:return 'pass'
    if y.phase==0:return 'out'
    if y.phase==1:return 'cancelled'
    if y.phase==2:
        return 'path' if y.via else 'ally' if y.side in (1,3) else 'occupied' if y.side==2 else 'blocked'
    if y.phase==3:return 'no_target' if y.target!=2 else 'no_strike'
    if y.phase==4:return 'move_only'
    assert y.phase in (5,6)
    return 'done'



def names(e):return Counter((e._asdict()))

def settle(t):
    R,P,O,G,B,D,A,F=(t.events[i]for i in 'RPOGBDAF')
    assert R.keys()==F.keys()<=P.keys()
    assert G.keys()=={i for i,v in O.items()if v.ran}
    totals=defaultdict(Counter)
    screens=[]
    issued=set()
    for i,p in sorted(P.items()):
        if i in R:
            rev=R[i]
            opts=A[i]
            assert len(opts)==rev.size==len({a.slot for a in opts})
            assert rev.nodes==sum(a.nodes for a in opts)<=96
            assert any(a.slot==rev.chosen and a.feasible and a.visits>0 for a in opts)
            r=totals["national"]
            r.update(reviews=1,nodes=rev.nodes,offers=rev.size)
            for a in opts:
                assert bool(a.nodes)==bool(a.feasible) and bool(a.visits)==bool(a.support)
                if a.feasible and not a.support:
                    assert a.nodes==a.horizon==a.stage==1 and a.slot!=rev.chosen
                    screens.append([i,rev["round"],rev.actor,a.slot,a.base,a.switch,a.total])
                tag='chosen'if a.slot==rev.chosen else'filtered'if not a.feasible else'other'if a.support else'screen'
                r[tag]+=1
                r[tag+'_nodes']+=a.nodes
                r[tag+'_visits']+=a.visits
                r[tag+'_support']+=a.support
            state=verify.book(B[i])
            verify.orders(totals["commitment"],None,D[i],state,t.events['S'][i])
            roster=verify.roles(state)
        if i in G:
            assert p.valid
            v=O[i]
            g=totals['genomes']
            assert sum(bool(a.kind)for a in G[i])==v.picks
            assert len(G[i])==v.own==len({a.unit for a in G[i]})
            g.update(slots=v.own,moves=v.picks,calls=1,open=int(bool(verify.span(p))),assigned=int(p.unit in roster))
            if p.unit in roster:
                g['other_binding']+=verify.sig(roster[p.unit])!=verify.sig(p)
            for col in ["eval","replay","reused","reuse_deep","second","third","deferred"]:
                cost=totals["search"]
                cost[col]+=v[col]
                cost["max_"+col]=max(cost["max_"+col],v[col])
        for part in range(verify.span(p)):
            j=i+1+2*part
            assert j not in issued and t.commands[j]["round"]==rev["round"]
            issued.add(j)
            verify.command(p,t.commands[j],part)
            totals['execution']['first'if not part else'following']+=1
    assert issued=={j for j,a in t.commands.items()if a.delegated}
    totals['execution']['advisor']=len(t.commands)-len(issued)
    return {**{k:dict(v)for k,v in totals.items()},"screens":screens}


def account(root,label):
    place="collision"if (root/"collision"/(label+".proof")).is_file()else"paid"
    t,n,y,q,z,proof=load(root,label,place=place)
    recorded=settle(t)
    R,P,O,G=(t.events[a]for a in "RPOG")
    count=defaultdict(Counter)
    case=[]
    examples={}
    def save(topic,i,a,obs,later,proof_x,first):
        if topic in examples:return
        examples[topic]=[i,list(verify.gene_key(a)),int(a.conditional),list(obs),list(verify.plan_key(first)),
                         None if not later else [later.tick,*verify.plan_key(later)],
                         list(proof_x)if proof_x else None]
    for e in z.values():
        assert e.step in P and e.queries in (0,1)and e.attacks in (0,1)
        count['billed'].update(moves=e.queries,nodes=e.nodes,strikes=e.attacks)
    for i,e in n.items():
        assert e.calls==e.shallow+e.repeat and (e.shallow,e.repeat)==(O[i].eval,O[i].replay)
        assert bool(e.rejects)==any(1<=b.phase<=4 for b in y[i])
        assert e.rejects==sum(1<=b.phase<=4 for b in y[i])
        assert e.copies>=1
        for k,v in names(e).items():
            if k!='step':count['paid'][k]+=v
        count['paid']['witnesses']+=1
        count['paid']['several']+=e.copies>1
        count['paid']['flagged']+=e.rejects>0
        for g,e0 in zip(G[i],y[i],strict=True):
            assert (g.slot,g.unit)==(e0.slot,e0.actor)
            if not g.kind:assert not e0.phase
            if g.kind and e0.phase:assert g.source==e0.at
            if e0.phase==4:assert g.kind==3
            if e0.phase==5:assert g.kind==2
            if e0.phase==6:assert g.kind in (1,3)
            if e0.phase in (1,2):assert g.kind>=2
            count['phases'][code(e0,g)]+=1
            if g.kind:
                count['phase_by_gate'][('conditional_'if g.conditional else 'ordinary_')+code(e0,g)]+=1
            if e0.follow:count['branches'][str(e0.follow)]+=1

    chunks=defaultdict(list)
    for i in sorted(P):
        if i in R:cut=i
        assert R[cut].actor==P[i].actor
        chunks[cut].append(i)
    assert chunks.keys()==R.keys()
    used=set()
    for cut,steps in chunks.items():
        later={}
        last=set()
        for i in reversed(steps):
            p=P[i]
            if not p.valid:continue
            if i in G:
                selected=next(j for j,g in enumerate(G[i])if verify.gene_key(g)==verify.plan_key(p))
                active=bool(verify.span(p))
                assert not active or y[i][selected].phase in (5,6)
                count['opening']['orders'if active else 'wait']+=1
                earlier=True
                before=i
                order=[]
                for j,(g,obs)in enumerate(zip(G[i],y[i],strict=True)):
                    if j==selected:continue
                    recent=g.unit not in last
                    last.add(g.unit)
                    if not g.kind:continue
                    point=q.get((i,g.unit))
                    after=later.get(g.unit)
                    if point:
                        assert after and point.step==after.tick and i<point.step
                        used.add((i,g.unit))
                    else:assert not after,(i,g.unit,after.tick)
                    done=code(obs,g)=='done'
                    if j<selected and active:
                        assert not done
                        count["opening"]["skipped"]+=1
                    same=after and verify.gene_key(g)==verify.plan_key(after)
                    tag="done"if done else "partial"if obs.phase==4 else "declined"
                    group="conditional" if g.conditional else "ordinary"
                    if point:
                        assert not same or (point.gate in (0,13)and point.original!=-1)
                        count["gates"][str(point.gate)]+=1
                        if point.original<0:count["gates"]["replaced"]+=1
                    status=("missing" if not point else "occupied" if point.gate==6 else
                            "target" if point.gate==10 else "unobservable" if point.gate in (1,5,9)
                            else "changed" if point.gate not in (0,13)
                            else "same" if same else "in_menu" if point.present==1 else
                            "off_menu" if point.present==0 else "outside")
                    if done:
                        order.append((g.unit,after.tick if same else 0))
                        if same and after.tick>before:before=after.tick
                        else:earlier=False
                    if done and after and status=='in_menu':
                        if recent:count['last_other']['waiting' if verify.span(after)==0 else 'redirected']+=1
                        if verify.sig(p)!=verify.sig(after):count['other']['orders']+=1
                        if p.lead!=after.lead:count['other']['another_anchor']+=1
                        if after.via_tile==g.landing and g.kind>=2:count['other']['landed']+=1
                        if verify.span(after)==0:count['other']['waiting']+=1
                    if done and point and point.gate==13:
                        count['compound'][status]+=1
                    for measure in (["every","recent"]if recent else ["every"]):
                        count[measure+'_'+tag][status]+=1
                        count[measure+'_'+tag+'_'+group][status]+=1
                    if done and point and point.gate in (0,13):
                        col='ready' if point.gate==0 else 'preliminary'
                        if not same and point.present==1:col+='_declined'
                        elif same:col+='_same'
                        elif point.present==0:col+='_absent'
                        else:col+='_outside'
                        count["recheck"][col]+=1
                    save(tag+'_'+status,i,g,obs,after,point,p)
                    case.append((i,g.unit,tag,status,group,int(recent),0 if not point else point.step))
                if order:
                    count['suffix']['multi']+=1
                    count['suffix']['same']+=all(e[1]for e in order)
                    count['suffix']['monotone']+=earlier
                    if earlier:
                        sequence=[k for k,_ in order]
                        releases=[P[s].unit for s in steps if i<s<=before and P[s].valid and
                                  P[s].kind in (65568,65584,65600,65616) and verify.span(P[s])]
                        count['suffix']['consecutive']+=sequence==releases
            if p.valid and p.kind in (65568,65584,65600,65616):
                later[p.unit]=p
                last.discard(p.unit)
    assert used==set(q)
    assert count['opening']['orders']==recorded['genomes']['open']
    assert len(case)+count['opening']['orders']==recorded['genomes']['moves']
    assert count['every_done']['same']+count['every_done']['in_menu']==sum(count['recheck'][k]for k in
        ('ready_same','ready_declined','preliminary_same','preliminary_declined'))
    assert count['suffix']['consecutive']<=count['suffix']['monotone']<=count['suffix']['same']
    return dict(fingerprint=proof,steps=t.steps,cost=bill(root/place/(label+'.tsv')),collision=t.collision,
                readout={k:dict(v)for k,v in count.items()},orders=recorded,examples=examples),sorted(case)


def run(x):
    return {p.stem:account(x,p.stem)[0]for d in ('paid','collision')for p in sorted((x/d).glob('*.proof'))}


if __name__=='__main__':print(json.dumps(run(Path(sys.argv[1])),sort_keys=True,indent=1))
