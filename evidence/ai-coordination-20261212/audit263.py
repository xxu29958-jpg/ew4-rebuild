"""Reconstruct conditional continuation comparisons using logs, paid work and applied steps."""
from collections import Counter,defaultdict,namedtuple
from pathlib import Path
import sys,json
if not __debug__:raise RuntimeError("assertions required")
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
import draw263
import audit256 as log
import audit262 as witness
from audit259 import bill,sha

spec="c8835230142774a59f7fd2473a1e59fc4b86e267fb7906961d5a4e4bb566eb62"
binary="becc22903f372a6dcd7d27b48a9fc915ccf691983d6eb9d6d15e1359a962ffeb"
none=-(2**63)
types={tag:namedtuple(tag,cols) for tag,cols in dict(
    P="step cycle seat rank high live calls extensions matched closed selected",
    V="step index head rank first second third total horizon",
    L="step old unit slot sector mission site src kind via target now what dest goal same aligned offered immediate ok deep done head exposed leading high any tested legal tag",
    I="step unit source kind via target phase sector mission site spent defender",
    A="step index phase head",D="step tag").items()}


def manifest(x):
    assert sha(x/'cohort.json')==spec and sha(x/'reference/ledger.exe')==binary
    a=draw263.sample(x.parent/'sites261')
    assert a==json.loads((x/'cohort.json').read_bytes())['cases']
    return a


def collect(x,group,key,src,mode):
    place=x/group
    folder=place/key
    checked=place/(key+'.proof')
    path=place/(key+'.log')
    records=place/(key+'.receipts')
    receipt=bill(path)
    p=json.loads(checked.read_bytes())
    assert p['input']==sha(src) and p["mode"]==mode and p["executable"]==binary
    for k,h in p['normal'].items():assert sha(folder/k)==h
    assert p['observed']=={q.name:sha(q)for q in records.iterdir() if q.is_file()}
    first=src.read_bytes()
    replay=(folder/'initial.ew4save').read_bytes()
    assert int.from_bytes(first[8:12],"little")==29 and first[:12]==replay[:12]
    skip=5+len(first)-len(replay)
    assert skip in (5,17) and replay[-5]==0 and first[-skip]==int(skip==17)
    assert first[20:-skip]==replay[20:-5]
    if mode:assert first==replay
    lines=path.read_text("utf8").splitlines()
    assert json.loads(lines.pop())==p['last']
    assert p['last']['steps']==int((folder/'steps.txt').read_text())
    events={i:{} if i in log.UNIQUE else defaultdict(list)for i in log.KEYS.keys()|set('DBH')}
    skipped=[]
    visits=Counter()
    for line in lines:
        values=line.split()
        k=values[0]
        e=log.parse(values)
        visit=visits[e.tick] if k in 'GOPT' else 0
        which=(e.tick,visit) if visit else e.tick
        if k in log.UNIQUE:
            assert which not in events[k]
            events[k][which]=e
        else:
            events[k][which].append(e)
        if k=='P':
            if visit:
                last=events['P'][e.tick if visit==1 else (e.tick,visit-1)]
                assert last.via==e.via=='local_advisor' and not log.span(last)
                skipped.append(last)
            visits[e.tick]+=1
    setup,=log.tab(folder,'experiment')
    assert setup.steady==1 and setup.domination in (0,1) and setup.tuning=='standard'
    assert setup.player_policy==setup.enemy_policy=="enhanced"
    economy=Counter(steps=p['last']['steps'],ns=receipt['ns'],peak=receipt['peak'])
    cmds=list(log.tab(folder,'commands'))
    table={v.step:v for v in cmds}
    assert len(table)==len(cmds)
    used=set()
    economy['advisor_skips']+=len(skipped)
    for v in events['P'].values():
        tick=v.tick
        if tick in table and not table[tick].delegated:
            c=table[tick]
            assert not c.delegated and c.seat==v.actor==setup.seat
            if log.span(v):
                kind=dict(move=1,attack=3,steady_attack=3,card=4,repair=17,reform=15,trade=13)[c.kind]
                log.command(v,log.Entry(c,unit=v.unit,kind=kind,delegated=1),0)
                economy['advisor_primary']+=1
                economy['advisor_conditional']+=log.span(v)>1
            continue
        for part in range(log.span(v)):
            j=tick+1+2*part
            assert j not in used
            used.add(j)
            c=table[j]
            # Normal commands.tsv has tile, not unit. Identity checked against I/G separately.
            assert c.delegated and c.seat==v.actor,(v,c,table.get(tick))
            if c.kind==10:
                assert v.kind==65584 or (part==1 and v.kind==65600)
                economy["steady_attack"]+=1
            probe=log.Entry(c,unit=v.unit,kind=3 if c.kind==10 else c.kind)
            log.command(v,probe,part)
            economy['follow' if part else 'first']+=1
    assert used=={v.step for v in cmds if v.delegated}
    economy['advisor']+=len(cmds)-len(used)
    for i,v in events['R'].items():
        offers=events['A'][i]
        assert v.size==len(offers)==len({e.slot for e in offers})
        assert v.nodes==sum(e.nodes for e in offers)<=96
        assert any(e.slot==v.chosen and e.support and e.feasible for e in offers)
        economy.update(reviews=1,nodes=v.nodes,offers=v.size)
        for item in offers:
            assert bool(item.feasible)==bool(item.nodes)and bool(item.visits)==bool(item.support)
            label='picked'if item.slot==v.chosen else'other'if item.support else'screen'if item.feasible else'rejected'
            economy[label]+=1
            economy[label+'_nodes']+=item.nodes
        book=log.book(events['B'][i])
        notes=Counter()
        log.orders(notes,None,events['D'][i],book,events['S'][i])
        economy.update({k:notes[k]for k in ('directives','bindings','line_rows')})
    G=events["G"]
    assert G.keys()=={t for t,v in events["O"].items() if v.ran}
    for tick,genes in G.items():
        q=events['O'][tick]
        assert q.own==len(genes)==len({g.unit for g in genes})
        assert q.picks==sum(g.kind!=0 for g in genes)
        assert q.eval<=52 and q.replay<=9 and max(q.second,q.third)<=10
        for name in 'eval replay reused reuse_deep second third deferred'.split():
            economy[name]+=q[name]
            economy['max_'+name]=max(economy['max_'+name],q[name])
        economy['search']+=1
    coded={k:defaultdict(list) for k in types.keys()|witness.record.keys()|{'J'}}
    for name in ('detail','paid'):
        for line in (records/name).read_text('utf8').splitlines():
            k,*raw=line.split()
            w=list(map(int,raw))
            if k=='J':
                economy['alias']+=1
                continue
            ctor=types[k] if k in types else witness.record[k]
            event=ctor(*w)
            coded[k][event.step].append(event)
    assert coded['P'].keys()==coded['N'].keys()==coded['Y'].keys()==({1} if mode else G.keys())
    rounds=list(log.tab(folder,'rounds'))
    assert setup.observation_rounds==rounds[0]['round']+(3 if mode else 0)
    assert all(v.focal_seat==setup.seat for v in rounds)
    assert len(rounds)%32==0 and all({v.seat for v in rounds[i:i+32]}==set(range(32))for i in range(0,len(rounds),32))
    return log.Entry(events=events,coded=coded,setup=setup,rounds=rounds,folder=folder,records=records,
                     economy=economy,proof=p,hash=sha(checked),commands=cmds)


def serialize(q):
    return dict(proof=q.hash,bill=q.economy,input=q.proof['input'],end=q.proof['last'],
                initial=q.proof['normal']['initial.ew4save'],final=q.proof['normal']['final.ew4save'])


def saved(alt,p):
    return [alt.unit,*alt[11:15],*alt[7:11],p.rank,alt.high,alt.old,p.seat,p.cycle,p.calls,
            p.extensions,alt.immediate,alt.deep]


def stats(v,r,q):
    assert len({e.index for e in v})==len(v)==r.extensions
    assert v and all(0<=e.index<r.calls and e.horizon in range(4) for e in v)
    assert max(e.rank for e in v)==r.high and r.high>=r.rank>=r.live
    assert r.matched and r.closed and 0<=r.selected<r.calls
    assert r.rank==q.selected
    assert any((e.first,e.second,e.third,e.total,e.rank)==(q.first,q.delta,q.gain,q.total,q.selected)for e in v)


def values(alt,A,V,p):
    assert len(A)==len({a.index for a in A})==alt.immediate
    assert all(0<=a.index<p.calls for a in A)
    good=[a for a in A if a.phase>=5]
    starts=[a for a in A if a.head==alt.slot]
    results={v.index:v for v in V}
    assert all(a.head==results[a.index].head for a in A if a.index in results)
    def ranks(pool):return [results[a.index].rank for a in pool if a.index in results]
    leads=ranks([a for a in starts if a.phase>=5])
    assert (len(good),len(ranks(A)),len(ranks(good)),len(starts),len(ranks(starts)),len(leads),
            max(leads,default=none),max(ranks(good),default=none))==alt[19:27]
    assert alt.same==(alt[7:11]==alt[11:15])
    assert alt.legal<=alt.tested<=alt.offered
    assert not alt.tested or (alt.aligned and not alt.same)
    if alt.tag:
        assert alt.legal and alt.what and alt.leading>0
        assert alt.tag==(1 if alt.high==p.rank else 2 if alt.high<p.rank else 3)
    if alt.leading:assert alt.high<=alt.any<=p.high


def classify(a):
    if a.same:return 'retained'
    if not a.aligned:return 'shifted'
    if not a.offered:return 'omitted'
    if not a.legal:return 'guarded'
    if not a.immediate:return 'not_sampled'
    if not a.ok:return 'not_realised'
    if not a.done:return 'first_only'
    if not a.leading:return 'inside'
    if a.tag==1:return 'equal'
    if a.tag==2:return 'lower'
    if a.tag==3:return 'above'
    return 'other'


def flow(t):
    P,G,O,T=(t.events[k] for k in 'PGOT')
    C,V,L,I,A,D,N,Y=(t.coded[v] for v in 'PVLIADNY')
    n=Counter()
    ledger={}
    latest={}
    term=None
    entries=[]
    for q in P.values():
        tick=q.tick
        if tick in C:assert q is t.events['P'][tick]
        if tick in C:
            p,=C[tick]
            v=V[tick]
            stats(v,p,O[tick])
            details,=N[tick]
            assert p.seat==q.actor
            if term!=(p.seat,p.cycle):
                latest={}
                term=p.seat,p.cycle
            c=O[tick]
            assert (p.calls,details.shallow,details.repeat)==(details.calls,c.eval,c.replay)
            assert p.calls==c.eval+c.replay
            assert len(Y[tick])==len(G[tick])
            n.update(extended=len(v),billed=p.calls,same_result=p.closed,aliases=p.matched,
                     priced=len([e for e in v if e.rank==p.rank]),ranked=1,
                     tied=sum(e.rank==p.rank for e in v)>1,
                     over=int(p.high>p.rank),no_head=int(p.live==none),
                     high_head=int(p.live==p.rank),better=evaluate_better(v,p),
                     head_gap=p.live!=none and p.live<p.rank)
            for e in v:
                n['horizon'+str(e.horizon)]+=1
                n['headless']+=e.head<0
                n['distinct_total']+=e.rank!=e.total
            if tick not in I:
                assert q.winner!='oep_tactics'and T[tick].outcome=='oep_wait_fallback'
                n['declined']+=1
            else:
                chosen,=[u for u in I[tick] if u.spent]
                assert q.winner=='oep_tactics' and q.valid
                assert (chosen.unit,*chosen[2:6])==log.plan_key(q)
                assert len(I[tick])==len(G[tick])
                books={r.unit:r for r in G[tick]}
                paid={r.actor:r for r in Y[tick]}
                assert set(paid)==set(books)=={u.unit for u in I[tick]}
                for u in I[tick]:
                    assert u[7:10]==chosen[7:10]
                    assert paid[u.unit].phase==u.phase
                    assert (u.unit,*u[2:6])==log.gene_key(books[u.unit]) or (u.spent and not u.kind)
                pre=latest.get(chosen.unit)
                eligible=bool(pre and pre.kind and pre.phase>=5)
                assert eligible==(tick in L),(tick,pre,L.get(tick))
                if eligible:
                    a,=L[tick]
                    assert (a.old,a.unit,*a[7:11])==(pre.step,pre.unit,*pre[2:6])
                    assert a[11:15]==chosen[2:6] and a[4:7]==chosen[7:10]
                    assert a.slot==books[a.unit].slot
                    if a.aligned:assert a[4:7]==pre[7:10] and a.now==a.src
                    values(a,A.get(tick,[]),v,p)
                    label=classify(a)
                    n[label]+=1
                    n.update(seen=1,accepted=a.same,position=a.aligned,listed=a.offered>0,
                             checked=a.tested,passed=a.legal,paid=a.immediate>0,
                             simulated=a.ok>0,continued=a.done>0,head=a.leading>0,
                             tried=a.immediate,deep=a.deep,as_first=a.leading,
                             repeated=a.offered>1,
                             retained_no_comparison=a.same and not a.leading,
                             inside_top=not a.same and a.any==p.rank,
                             causal_idle=a.what==0,conditional=a.kind==3)
                    entries.append([tick,p.rank,*a[1:],label])
                    if a.tag in (1,2):
                        tag='tie'if a.tag==1 else 'strict'
                        if tag not in ledger:
                            d,=D[tick]
                            assert d.tag==a.tag
                            request=saved(a,p)
                            assert request==list(map(int,(t.records/(tag+'.txt')).read_text().split()))
                            ledger[tag]=[tick,request]
                for u in I[tick]:
                    latest[u.unit]=u
        if q.valid and q.kind in (65568,65584,65600,65616):
            latest.pop(q.unit,None)
    assert n["seen"]==len(L) and n["ranked"]==len(C)
    assert D.keys()=={v[0]for v in ledger.values()} and A.keys()<=L.keys()
    assert ledger.keys()=={p.stem for p in t.records.glob("*.txt")}
    return dict(count=n,selected=ledger,entries=entries)


def evaluate_better(v,p):
    return sum(1 for q in v if q.rank>p.rank)


def observations(x,cases):
    result={}
    for k,d in cases.items():
        t=collect(x,'take',k,Path(d["path"]),0)
        assert t.rounds[0]['round']==d["round"] and t.proof['input']==d['source']
        result[k]=dict(**serialize(t),**flow(t),tier=d['tier'],test=d['check'],
                       round=d['round'],begin=d["actor"],focal=t.setup.seat,dom=t.setup.domination)
    return result


def select(cohort,path,check):
    used=set()
    for key,v in sorted(cohort.items(),key=lambda item:item[1]['source']):
        if v['check']!=check:continue
        for tag in ('tie','strict'):
            group=v['tier'],tag
            record=path/(key+'.receipts')
            if group in used or not(record/(tag+'.txt')).is_file():continue
            used.add(group)
            yield key,tag


def demand(t):
    fields="round seat kind source target card offer delegated".split()
    return [t[k]for k in fields]


def receipt(t,seat):
    def snapshots(at):
        return [[r[k]for k in "seat cities units strength gold industry food".split()]for r in at]
    last=snapshots(t.rounds[-32:])
    assert [row[0]for row in last]==list(range(32))
    damage=defaultdict(Counter)
    for e in log.tab(t.folder,'exchanges'):
        if not e.applied:continue
        for i,j,own,other in [(e.seat,e.defender,e.actor_loss,e.victim_loss),
                              (e.defender,e.seat,e.victim_loss,e.actor_loss)]:
            if i==seat:
                assert j!=seat
                damage[j].update(lost=own,dealt=other,count=1)
    return dict(**serialize(t),setup=[t.setup.seat,t.setup.seed,t.setup.advisor_seed,t.setup.domination],
                first=[demand(v)for v in t.commands[:3]],
                position=last,direct={str(k):v for k,v in sorted(damage.items())})


def compare(x,k,tag,case):
    source=x/'take'/(k+'.receipts')/(tag+'.ew4save')
    original=collect(x,'take',k,Path(case['path']),0)
    tick,offer=flow(original)['selected'][tag]
    base,=original.coded['P'][tick]
    found,=original.coded['L'][tick]
    arms=[]
    for mode in (1,2):
        t=collect(x,'trials',k+'-'+tag+'-'+str(mode),source,mode)
        a,=t.coded['P'][1]
        z,=t.coded['L'][1]
        assert a[1:]==base[1:] and z[1:]==found[1:] and saved(z,a)==offer
        for typ in 'GOKT':
            def cut(game,tick):
                v=game.events[typ][tick]
                return [{k:d for k,d in i.items()if k!='tick'}for i in (v if isinstance(v,list) else [v])]
            assert cut(original,tick)==cut(t,1),(k,tag,typ)
        pre=t.events['P'][1]
        assert pre.winner=='oep_tactics' and pre.actor==a.seat
        assert log.plan_key(pre)==(offer[0],*offer[1 if mode==1 else 5:5 if mode==1 else 9])
        assert t.commands[0].step==2 and t.commands[0].delegated
        assert t.setup.domination==original.setup.domination and t.setup.seat==original.setup.seat
        assert t.rounds[0]['round']==a.cycle
        arms.append(t)
    t,u=arms
    assert t.setup==u.setup and t.rounds[:32]==u.rounds[:32]
    assert t.proof['input']==u.proof['input']==t.proof['normal']['initial.ew4save']
    suffix=[demand(z)for z in original.commands if z.step>=tick]
    assert suffix and suffix==[demand(z)for z in t.commands if z['round']==a.cycle],(k,tag,'suffix')
    i=next((j for j,(p,q) in enumerate(zip(t.commands,u.commands),1) if demand(p)!=demand(q)),0)
    if not i:
        assert t.commands==u.commands and t.proof['last']==u.proof['last']
        for name in ('rounds.tsv','commands.tsv','exchanges.tsv','final.ew4save'):
            assert t.proof['normal'][name]==u.proof['normal'][name]
    assert i in (0,1,2)
    diff=[
        w.seat for v,w in zip(t.rounds[-32:],u.rounds[-32:])
        if any(v[e]!=w[e] for e in ('cities','units','strength','gold','industry','food'))]
    return dict(key=k,tag=tag,test=case['check'],seat=a.seat,round=a.cycle,offer=offer,gap=a.rank-z.high,
                suffix=len(suffix),changed=i,seats=diff,arms=[receipt(s,a.seat)for s in arms])


def study(x):
    cases=manifest(x)
    obs=observations(x,cases)
    pairs=[]
    for test in (False,True):
        for k,tag in select(cases,x/'take',test):
            pairs.append(compare(x,k,tag,cases[k]))
    for group in obs.values():
        for row in group['entries']:
            del row[4:8]  # omit local slot and order
    for pair in pairs:
        for arm in pair['arms']:
            arm['position']=[u for u in arm['position'] if u[0]==pair['seat'] or u[0] in pair['seats']]
    return dict(seal=spec,binary=binary,cohort=obs,pairs=pairs)


if __name__=='__main__':
    print(json.dumps(study(Path(sys.argv[1])),sort_keys=True,separators=(',',':')))
