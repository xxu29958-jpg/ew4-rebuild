"""Rebuild paid station quotes, issued plans and end-of-country recovery."""
from collections import defaultdict,Counter
from pathlib import Path
from hashlib import sha256
import json,sys
if not __debug__:raise RuntimeError('assertions required')
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
import draw264
from audit259 import sha,bill
import audit256 as log
from audit263 import demand,receipt
manifest='6a1d756b0f35ca9e9137f2fac90fed96199f13acf5e8ae764b90012fe8095b74'


def block(file):
    d={}
    for raw in file.read_text("utf8").splitlines():
        tag,*v=raw.split()
        if tag=='@':
            k=v[0]
            assert k not in d
            d[k]=[]
        d[k].append((tag,v))
    return d


def load(x,arm,name,cases):
    d=x/arm
    record=d/(name+'.dat')
    path=d/(name+'.trace')
    infile=d/(name+'.in')
    proof=json.loads((d/(name+'.proof')).read_bytes())
    assert proof['log']==sha(path) and proof['stats']==sha(record) and proof['input']==sha(infile)
    assert proof['binary']==sha(d/'seat.exe')
    summary=bill(path)
    summary.update(audit=proof['stats'],tool=proof['binary'],source=proof['input'])
    dataset=block(path)
    traces=block(record)
    assert list(dataset)==list(traces)==proof['keys']
    assert infile.read_text('utf8').splitlines()==[' '.join((k,cases[k]["source"],cases[k]["path"]))for k in dataset]
    return {k:(v,traces[k]) for k,v in dataset.items()},summary


def max_cost(v,b):
    assert v.eval<=52 and v.replay<=9 and max(v.second,v.third)<=10
    for k in ('eval','replay','second','third','reused','reuse_deep','deferred'):
        b[k]+=v[k]
        b["max_"+k]=max(b["max_"+k],v[k])


def national(events,n):
    for i,e in events['R'].items():
        opts=[w for w in events['A'] if w.tick==i]
        assert e.size==len(opts) and e.nodes==sum(v.nodes for v in opts)<=96
        assert any(v.slot==e.chosen and v.feasible and v.support for v in opts)
        for v in opts:
            label='chosen' if v.slot==e.chosen else 'other' if v.support else 'screen' if v.feasible else 'ineligible'
            n[label]+=1
            n[label+'_nodes']+=v.nodes
        n.update(reviews=1,nodes=e.nodes)


def collect(lines,audit,case,new):
    trace=defaultdict(list)
    details=defaultdict(list)
    events={k:{} if k in log.UNIQUE else [] for k in log.KEYS.keys()|set('DBH')}
    for t,v in lines:
        if t in events:
            w=log.parse([t,*v])
            if t in log.UNIQUE:
                assert w.tick not in events[t]
                events[t][w.tick]=w
            else:events[t].append(w)
        trace[t].append(v if t in ['@','=','~'] else list(map(int,v))if t not in events else w)
    for t,v in audit[1:]:
        details[t].append(list(map(int,v)))
    h,=trace['@']
    end,=trace['=']
    assert (h[1],int(h[2]),int(h[3]))==(case['source'],case['seat'],case['cycle'])
    n=Counter(steps=int(end[0]),prompts=int(end[-2]),records=len(trace['$']))
    assert n['steps']==len(trace['~'])+len(trace['!'])
    rng=h[5]
    for tick,status,prev,post in trace['~']:
        assert prev==rng or any(q[0]==int(tick)-1 for q in trace['!'])
        rng=post
    assert rng==end[4] or [n['steps']]in trace['!']
    national(events,n)
    paid={e[0]:e for e in details["N"]}
    assert set(paid)=={q.tick for q in events['O'].values()if q.ran}=={g.tick for g in events['G']}
    for i,d in paid.items():
        v=events['O'][i]
        assert (v.eval,v.replay)==tuple(d[2:4]) and d[1]==v.eval+v.replay
        n.update(search=1,sampled=d[1],moves=d[9],panic=d[10],zero=d[11])
        max_cost(v,n)
    chosen=defaultdict(set)
    for i,j,s in trace["Z"]:
        assert s==events['O'][i].first and j<paid[i][1]
        assert j not in chosen[i]
        chosen[i].add(j)
    assert chosen.keys()==paid.keys()
    last={}
    for q in trace['Q']:
        tick,actor,uid,at,hp,limit,supply,disabled,blocked,cool,requested,pressure,age,used,final,industrial=q
        assert actor==case['seat'] and uid not in last
        assert not disabled or supply==0
        ok=not pressure and age<2 and (requested or (not blocked and cool<=0))
        assert used==(min(limit-hp,supply)if ok else 0)
        assert used>=0 and used<=final-hp and industrial>=0
        n.update(settled=1,station=used,other_hp=final-hp-used,industrial=industrial)
        last[uid]=q
    missed=[]
    chosen_offers={}
    trials=set()
    for w in trace['W']:
        i,j,f,uid,src,dst,hp,limit,supply,change,lock,request,stress,cool,attack,facility,age,quote=w
        assert 0<hp<=limit and hp*100<=limit*40 and supply>0
        assert lock==bool(attack or cool>0) and j<paid[i][1]
        assert (i,j,f)not in trials
        trials.add((i,j,f))
        denied=(change and facility!=255) or stress or (lock and not request)
        old=min(limit-hp,supply)
        assert quote==(0 if denied and new else old)
        n['quoted']+=1
        n['denied']+=bool(denied)
        n['undue']+=denied and quote!=0
        n['transfer']+=change and facility!=255
        n['fatigue']+=stress
        n['spent']+=lock and not request
        if not denied:continue
        missed.append(w)
        if j in chosen[i]:
            same=[w[0],*w[2:]]
            assert chosen_offers.setdefault((i,uid),same)==same
    for v in trace["J"]:
        i,uid,src,dst,pressure,blocked,cool,req,amount,quote=v
        denied=pressure or ((blocked or cool>0)and not req)
        assert quote==(0 if new and denied else amount)
        n['relief']+=1
        if denied:missed.append(v)
    for v in trace["E"]:
        i,uid,src,dst,denied,amount,quote=v
        assert quote==(0 if new and denied else amount)
        n['engagement']+=1
        if denied:missed.append(v)
    joined=[]
    for (i,uid),item in sorted(chosen_offers.items()):
        q=last.get(uid,[])
        joined.append([item,q])
        n['winning']+=1
        n["located"]+=bool(q and q[3]==item[4])
        n["expired"]+=not q
        n["real_grant"]+=bool(q and q[3]==item[4] and q[13])
    commands={c[0]:c for c in trace['$']}
    assert all(c[-1]==1 for c in trace['$'])
    covered=set()
    for i,p in events['P'].items():
        for part in range(log.span(p)):
            j=i+1+part*2
            assert j not in covered
            c=commands[j]
            check=log.Entry(seat=case['seat'],source=c[3],target=c[4],kind=3 if c[2]==10 else c[2],
                            delegated=1,unit=c[1],card=c[5])
            log.command(p,check,part)
            covered.add(j)
    n["incoming"]=len(commands.keys()-covered)
    assert all(i<=2 for i in commands.keys()-covered)
    n["affected"]=len({w[0]for w in missed})
    n["members"]=len({(w[0],w[3],w[5])for w in missed if len(w)==18})
    summary=dict(bill=n,hit=bool(missed),selected=joined,rng=h[5],final=end[3],
                 first=min((w[0]for w in missed),default=None))
    return log.Entry(data=summary,trace=trace,events=events,missing=missed)


def controls(cases,run,flag):
    order=sorted((k for k,c in cases.items()if c['hold']==flag),key=lambda k:cases[k]['rank'])
    pending=[k for k in order if not run[k].data['hit']]
    chosen=set()
    for low,high in ((1,1),(2,20),(21,70),(71,999)):
        chosen.update([k for k in pending if low<=cases[k]['cycle']<=high][:2])
    return [k for k in order if k in chosen or run[k].data['hit']]


def compare(x,cases):
    b={}
    c={}
    expenses={}
    for arm,cuts,dst in [('legacy',('first','base','check'),b),('rest',('pilot','retained'),c)]:
        for name in cuts:
            raw,amount=load(x,arm,name,cases)
            expenses[arm+'/'+name]=amount
            for k,(u,v)in raw.items():
                assert k not in dst
                dst[k]=collect(u,v,cases[k],arm=='rest')
    assert b.keys()==cases.keys() and list(c)==controls(cases,b,False)+controls(cases,b,True)
    return b,c,expenses

def sig(tr):
    path=[(k,rows)for k,rows in sorted(tr.trace.items()) if k not in ('@','=') and rows]
    return sha256(json.dumps(path,sort_keys=True).encode()).hexdigest()


def shift(t,u):
    assert t.trace["@"]==u.trace["@"]
    def split(k):
        j,r=t.trace[k],u.trace[k]
        return next((i for i,(x,y) in enumerate(zip(j,r))if x!=y),None if len(j)==len(r)else min(len(j),len(r)))
    deltas={s:split(s)for s in ('P','$','O','G','W','Q','=')}
    if not t.data['hit']:
        assert not u.data['hit'] and t.trace==u.trace
    else:
        assert deltas['W']is not None
    assert (deltas['$']is None)==(deltas['=']is None)
    if deltas['P']is None:
        assert deltas['$']is None and t.data['rng']==u.data['rng']
        return dict(signals=[k for k,d in deltas.items()if d is not None])
    n=deltas["P"]
    left,right=t.trace["P"][n],u.trace["P"][n]
    assert left.tick==right.tick and left.actor==right.actor
    i=left.tick
    assert t.trace['~'][:i-1]==u.trace['~'][:i-1]and t.trace['~'][i-1][2]==u.trace['~'][i-1][2]
    assert t.trace['R']==u.trace['R']
    assert t.data['first']<=i and t.trace['O'][deltas['O']].tick<=i
    assert any(w[0]==i for w in t.missing)
    assert not any(w[0][0]==i for w in t.data["selected"])
    ot=t.events["O"][i]
    ou=u.events["O"][i]
    m=deltas['$']
    return dict(step=i,first=t.data['first'],diagnosis=t.trace['O'][deltas['O']].tick,
                instruction=[list(log.plan_key(e))for e in (left,right)],command=[a.trace['$'][m]for a in (t,u)],
                price=[[a.selected,a.first,a.delta,a.gain,a.total,a.eval,a.replay,a.second,a.third]for a in (ot,ou)])


def crossing(x,b,c,cases,costs):
    def projected(v):
        return dict(h=v.data["hit"],i=v.data['first'],f=v.data['final'],g=sig(v))
    out={}
    fingerprint=set()
    changed=[]
    for k in c:
        d=shift(b[k],c[k])
        v=cases[k]
        out[k]=dict(hold=v['hold'],round=v['cycle'],seat=v['seat'],digest=v['source'],
                   before=projected(b[k]),after=projected(c[k]),delta=d)
        if 'step' in d:
            mark=b[k].data['rng'],sig(b[k]),sig(c[k])
            if mark in fingerprint:continue
            fingerprint.add(mark)
            changed.append(k)
    frozen=defaultdict(list)
    for i,db in enumerate((b,c)):
        d=x/'rest'
        name='fixed'+str(i)
        f=d/(name+'.trace')
        file=d/(name+'.dat')
        j=json.loads((d/(name+'.proof')).read_bytes())
        assert j['exe']==sha(d/'fixed.exe') and j['log']==sha(f) and j['stats']==sha(file)
        assert j['input']==sha(d/'fork-input')
        costs[name]=dict(**bill(f),**j)
        observed=block(f)
        assert list(observed)==changed
        for k,lines in observed.items():
            n=out[k]['delta']['step']
            traces=defaultdict(list)
            X=defaultdict(list)
            V=defaultdict(list)
            for t,raw in lines:
                traces[t].append(raw)
                if t=='X':
                    step,idx,before,after=map(int,raw[:4])
                    assert len(X[step])==idx and before>=after
                    X[step].append((before,after,tuple(raw[4:])))
                if t=='V':
                    tick,idx,original,legacy,modern,reply,future,score,y,z,potential=map(int,raw)
                    assert original==[legacy,modern][i] and modern<=legacy
                    assert all(a[0]!=idx for a in V[tick])
                    V[tick].append([idx,legacy,modern,reply,future,score,y,z,potential])
            assert int(traces['='][0][0])==n
            for tag in 'PGZTOARK$~':
                def keep(w):
                    return w.tick<=n if isinstance(w,dict)else int(w[0])<=n
                assert traces[tag]==[list(map(str,w.values() if isinstance(w,dict)else w))
                                     for w in db[k].trace[tag]if keep(w)]
            spent=Counter()
            for t,values in X.items():
                e=db[k].events['O'][t]
                assert len(values)==e.eval+e.replay
                assert max(entry[i+1]for entry in V[t])==e.selected
                max_cost(e,spent)
            for v in V[n]:
                idx,old,new,response,follow,total,p2,p3,potential=v
                l,r,_=X[n][idx]
                assert potential==0 and old-new==l-r and total==[old,new][i]
            frozen[k].append((X[n],V[n],spent))
    for k,values in frozen.items():
        quotes={}
        stages=[]
        for X,V,n in values:
            raw={r[2]for r in X}
            paid={X[v[0]][2]for v in V}
            best=max(v[1+len(stages)]for v in V)
            winner={X[v[0]][2]for v in V if v[1+len(stages)]==best}
            for v in V:
                a,b,s=X[v[0]]
                quote=[a,b,*v[1:5],*v[6:]]
                assert quotes.setdefault(s,quote)==quote
            stages.append((raw,paid,winner))
        catalog=sorted(set().union(*(row[0]for row in stages)))
        out[k]['fixed']=[
            dict(spent=n,work=[[catalog.index(s),l,r]for l,r,s in X],deep=V)
            for X,V,n in values]
        out[k]['catalog']=[list(s) for s in catalog]
        out[k]['shared']=len(stages[0][1]&stages[1][1])
        out[k]['retention']=[[bool(a[2]&o)for o in stages[1-i][:2]]for i,a in enumerate(stages)]
    return out

def tally(cases):
    n=Counter()
    for v in cases:
        for k,w in v.items():
            if k.startswith('max_') or k=='peak':n[k]=max(n[k],w)
            else:n[k]+=w
    return n


def segment(dataset,keys):
    seen={}
    for k in keys:
        s=dataset[k]
        seen.setdefault((sig(s),s.data['rng']),k)
    return dict(files=len(keys),distinct=len(seen),hit=sum(dataset[k].data['hit']for k in keys),
                distinct_hit=sum(dataset[k].data['hit']for k in seen.values()),
                raw=tally(dataset[k].data['bill']for k in keys),
                unique=tally(dataset[k].data['bill']for k in seen.values()))


def live(x,side,k,prior,seat):
    d=x/side/'pairs'
    loc=d/k
    path=d/(k+'.log')
    proof=json.loads((d/(k+'.proof')).read_bytes())
    assert proof['normal']=={f.name:sha(f)for f in loc.iterdir()if f.is_file()}
    assert proof['before']==prior.trace['@'][0][1] and proof['binary']==sha(d/'follow.exe')
    lines=path.read_text('utf8').splitlines()
    summary=json.loads(lines.pop())
    assert summary==proof['summary'] and summary['steps']==int((loc/'steps.txt').read_text())
    cost=bill(path)
    n=Counter(steps=summary['steps'],peak=cost['peak'],ns=cost['ns'])
    events={'A':[],'R':{}}
    early=defaultdict(list)
    last=int(prior.trace['='][0][0])
    for row in lines:
        t,*raw=row.split()
        evt=log.parse([t,*raw])
        if t=='R':
            assert evt.tick not in events[t]
            events[t][evt.tick]=evt
        if t=='A':events[t].append(evt)
        if t=='O' and evt.ran:
            n["search"]+=1
            max_cost(evt,n)
        if evt.tick<=last:early[t].append(evt)
    for t in 'PGRTAOK':
        assert early[t]==prior.trace[t],(k,t)
    national(events,n)
    commands=list(log.tab(loc,'commands'))
    rounds=list(log.tab(loc,'rounds'))
    conf,=log.tab(loc,'experiment')
    assert conf.steady==1 and conf.tuning=="standard"and conf.player_policy==conf.enemy_policy=="enhanced"
    assert conf.observation_rounds==rounds[0]['round']+3
    assert all(z.focal_seat==conf.seat for z in rounds)
    assert len(rounds)==32*5 and summary['round']==rounds[0]['round']+4
    assert [[z.step,z.kind,z.source,z.target,z.card,z.offer]for z in commands if z.step<=last]==[
           [z[0],*z[2:7]]for z in prior.trace['$']]
    n['commands']=len(commands)
    n["outgoing"]=len(prior.trace['$'])
    t=log.Entry(economy=n,folder=loc,commands=commands,setup=conf,rounds=rounds,proof=dict(input=proof["before"],
                normal=proof["normal"],last=summary),hash=sha(d/(k+'.proof')))
    return dict(**receipt(t,seat),trace=cost['sha'],tool=proof['binary']),commands,rounds,conf


def pairs(x,cases,b,c,out):
    result={}
    used=set()
    n=Counter()
    for k in c:
        if 'fixed' not in out[k]:continue
        test=cases[k]['hold']
        if n[test]>=2:continue
        seat=cases[k]['seat']
        sides=[live(x,arm,k,state,seat) for arm,state in (("legacy",b[k]),("rest",c[k]))]
        (old,P,a,A),(new,Q,f,F)=sides
        assert A==F and a[:32]==f[:32]
        assert A.seed not in used and old["initial"]==new["initial"]
        used.add(A.seed)
        n[test]+=1
        j=next(i for i,(z,w)in enumerate(zip(P,Q))if demand(w)!=demand(z))
        assert [P[j].step,Q[j].step]==[l[0]for l in out[k]['delta']['command']]
        result[k]=dict(old=old,new=new,index=j+1,divergence=[demand(P[j]),demand(Q[j])],
                       actor=next(q.country for q in a if q.seat==seat),
                       seat=seat,games=2,seed=A.seed)
    return result


def build(x):
    assert sha(x/'manifest.json')==manifest
    cases=draw264.cases(x.parent)
    assert cases==json.loads((x/'manifest.json').read_bytes())['cases']
    b,c,pay=compare(x,cases)
    out=crossing(x,b,c,cases,pay)
    sizes={k:list(map(int,(x/(k+'.size')).read_text('utf8').split())) for k in ('legacy','rest')}
    assert sizes['legacy']==sizes['rest']
    train=[k for k in b if not cases[k]['hold']]
    test=[k for k in b if cases[k]['hold']]
    blocked={sig(b[k])for k in train}
    held=[k for k in test if sig(b[k])not in blocked]
    selected={k:[b[k].data['selected'],c[k].data['selected']] for k in c if
              b[k].data['selected'] or c[k].data['selected']}
    live_data=pairs(x,cases,b,c,out)
    return dict(sizes=sizes,sample=manifest,pilot=segment(b,train),held=segment(b,test),novel=segment(b,held),
                pilot_shared=len(blocked&{sig(b[k])for k in test}),
                baseline=segment(b,list(b)),against=segment(b,list(c)),after=segment(c,list(c)),
                receipt=selected,sites=out,pairs=live_data,expenses=pay,
                overlap=[k for k in c if k in test and k not in held])


if __name__=='__main__':
    print(json.dumps(build(Path(sys.argv[1])),sort_keys=True,separators=(',',':')))
