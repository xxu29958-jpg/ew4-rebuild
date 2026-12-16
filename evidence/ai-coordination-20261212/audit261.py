"""Rebuild pressure and transfer accounting from recorded host observations."""
from pathlib import Path
from fractions import Fraction
import sys
import json
if not __debug__:raise RuntimeError("assertions required")
sys.path.insert(0,str(Path(__file__).resolve().parent))
from ledger260 import traces,digest,sha
from audit259 import bill,rows,num,events

from collections import namedtuple,Counter,defaultdict
fields={k:namedtuple(k,'key '+cols)for k,cols in dict(
 Q='sector uid credit far1',O='sector site value link_axis',
 G='sector focus worth where cut expected b0 b1 n0 n1 total iso i0 i1',
 K='sector link axis seed0 seed1 c0 c1 pri',
 W='sector home worth app cut b0 b1 pri link total',
 A='sector focus target m uid origin hp eta add dist far eta2 new relief',
 E='sector focus worth home price app total sent relief cover exposed target',
 F='sector link restore target cut b0 b1 relief sent app total home worth'
).items()}
def scan261(f):
 out=defaultdict(list)
 for row in f.open(encoding='utf8'):
  key,n,*xs=row.strip('\n').split('\t')
  if n in fields:out[n].append(fields[n](key,*map(int,xs)))
 return out


def read_records(p):
    results=defaultdict(lambda:defaultdict(list))
    with p.open(encoding='utf8')as source:
        for row in source:
            k,typ,*raw=row.rstrip('\n').split('\t')
            if typ in events:
                results[k][typ].append(events[typ](*map(num,raw)))
            if typ in ("unknown","alt"):
                results[k][typ].append(tuple(map(int,raw)))
    return results


def terms(o):
    return tuple(v for n,v in zip(o._fields,o) if n not in ('relief','cover','price'))


def compare(u,v):
    assert u['key']==v['key']and u['input']==v['input']and u['ready']==v['ready']
    assert u['rng0']==v['rng0']and u['seat']==v['seat']and u['round']==v['round']
    assert 0<=int(u['nodes'])<=96 and 0<=int(v['nodes'])<=96
    delta=Counter(cuts=1,base=int(u['nodes']),result=int(v['nodes']))
    for key in u:
        if u[key]!=v[key]:delta[key]+=1
    return delta


def impact(obs):
    return Fraction((80+obs.price)*max(0,obs.app-obs.cover),obs.app)


def signals(left,right,obs):
    d0,d1=[scan261(f) for f in (left,right)]
    assert not d0["Q"] and not d0["O"]
    for tag in 'GKW':assert d0[tag]==d1[tag]
    c=Counter()
    sectors={}
    for g,w,o in zip(d1['G'],d1['W'],d1['O'],strict=True):
        group=(g.key,g.sector)
        assert group not in sectors and group==(w.key,w.sector)==(o.key,o.sector)
        sectors[group]=w
        c['sector']+=1
        if w.app:
            c['pressure']+=1
            assert g.focus==o.site>=0 and g.worth==o.value
            c['different_anchor']+=int(g.focus!=w.home)
        else:assert o.site<0
        assert w.link==g.cut and o.link_axis==g.expected
        if w.cut:
            assert g.expected in (0,1) and w.link>=0
            assert (w.b0,w.b1)==(g.expected==0,g.expected==1)
            c['link']+=1
            c['link_not_primary']+=int(g.expected!=w.pri)
        else:assert w.link<0 and not(w.b0 or w.b1)
    for k in d1["K"]:
        w=sectors[k.key,k.sector]
        assert w.link==k.link and (w.b0,w.b1)==(k.axis==0,k.axis==1)
        c["split_link"]+=1
    hit=set()
    for b,v in zip(d0["E"],d1["E"],strict=True):
        assert terms(b)==terms(v)
        for row in (b,v):
            assert row.cover==max(0,row.total-row.sent)+row.relief
            assert row.app>0 and row.exposed==(row.cover<row.app)
        assert 0<=v.relief<=b.relief
        w=sectors[v.key,v.sector]
        assert v.price==v.worth and b.price==w.worth and w.app==v.app
        c["read"]+=1
        c["anchor_reads"]+=int(v.home!=v.focus)
        c["wrong_price"]+=int(v.worth!=b.price)
        c["coverage_delta"]+=int(v.cover<b.cover)
        if impact(b)!=impact(v):
            c["impact"]+=1
            hit.add((b.key,b.sector,b.focus,b.home,b.app,b.cover,v.cover,str(impact(b)),str(impact(v))))
    unique=set()
    capped=set()
    delayed=set()
    for b,v,q in zip(d0['A'],d1['A'],d1['Q'],strict=True):
        assert terms(b)==terms(v)
        assert (v.key,v.sector,v.uid)==(q.key,q.sector,q.uid)
        assert v.eta in (1,2) and v.add==v.hp*(100 if v.eta==1 else 86)//100
        assert v.eta2 in (1,2,99)
        assert not v.far or (q.far1 and v.eta2==99)
        assert not q.far1 or v.eta2>1
        c["relief"]+=1
        tag=(v.key,v.origin,v.focus)
        assert v.new==(tag not in unique)
        unique.add(tag)
        credit=v.add
        if v.target!=v.focus:
            c["off_target"]+=1
            key=(v.key,v.uid,v.origin,v.focus)
            if key in obs:assert obs[key]==v.eta2
            obs[key]=v.eta2
            if v.far:credit=0
            elif q.far1 and v.eta==1:credit=v.hp*86//100
            if credit!=v.add:
                c["capped"]+=1
                capped.add((v.key,v.uid,v.origin,v.target,v.focus,v.eta,v.add,credit))
                if not credit:c['excluded']+=1
            if credit and (v.eta2>2 or (v.eta2==2 and credit>v.hp*86//100)):
                c['unconfirmed']+=1
                delayed.add(key)
        else:assert v.eta==v.eta2
        assert 0<=credit==q.credit<=v.add and v.relief<=b.relief
    c['probes_per_arm']=len(unique)
    c['caps_dedup']=len(capped)
    c['caps_states']=len(set(k[0]for k in capped))
    c['unconfirmed_keys']=len(delayed)
    for b,f in zip(d0['F'],d1['F'],strict=True):
        assert terms(b)==terms(f) and 0<=f.relief<=b.relief
        if f.link>=0:
            w=sectors[f.key,f.sector]
            assert f.link==w.link
            restored=f.restore and f.link==f.target
            assert f.cut==f.b0+f.b1==int(not restored)
            assert (f.b0,f.b1)==(w.b0*f.cut,w.b1*f.cut)
            c["matched_restore"]+=int(restored)
        elif f.restore:c["untagged_restore"]+=1
    return dict(c),sorted(hit)


def run(x):
    results={}
    ref={}
    observed={}
    known=set()
    inventory=list(rows(x,'inventory'))
    assert len(inventory)==len(set(u['hash']for u in inventory))
    assert all(int(v['skipped'])==int(int(v["prompts"])>0) for v in inventory)
    select={v['hash'] for v in inventory if int(v['app'])or int(v['link'])}
    results['sample']={'candidate':len(inventory),'blocked':sum(int(v['skipped'])for v in inventory),
                       'selected':len(select),'stat':bill(x/'inventory.tsv'),'pool':sha(x/'inventory.list')}
    for label in ('audit','core','held','fresh','alt'):
        p,q=[x/u/(label+'.tsv')for u in ('old','priced')]
        t=Counter()
        changed=[]
        targets=list(traces(p))
        if label!='alt':assert targets==list(traces(x.parent/'mass260'/'eligible'/p.name))
        else:assert select=={ v["input"]for v in targets }
        for b,a in zip(targets,traces(q),strict=True):
            assert b['input']not in known and b['key']not in ref
            known.add(b['input'])
            ref[b['key']]=a
            t.update(compare(b,a))
            if b!=a:changed.append(b['key'])
        stats,hits=signals(p.with_suffix('.parts'),q.with_suffix('.parts'),observed)
        results[label]={'cost':[digest(k)for k in (p,q)],'comparison':dict(t),
                        'different':changed,'measure':stats,'effects':hits}
    assert not ({y['hash']for y in inventory}-select)&known
    log={}
    for line in (x/'observed').read_text('utf8').splitlines():
        k,*vs=line.split()
        actor,src,dst,eta=map(int,vs)
        assert (k,actor,src,dst) not in log
        log[k,actor,src,dst]=eta
    assert log==observed
    results['route_keys']=dict(records=len(log),no_route=sum(v>2 for v in log.values()))
    for label in ("direct","observed"):
        p=x/"other2"/(label+".tsv")
        details=read_records(p.with_suffix('.parts'))
        t=Counter()
        changed=[]
        subset=set()
        for b in traces(p):
            k=b['key']
            assert k not in subset
            subset.add(k)
            a=ref[k]
            t.update(compare(a,b))
            if a['choice']!=b['choice']:changed.append([k,int(a['choice']),int(b['choice'])])
            assert not details[k]['unknown']
            for uid,src,focus,target,eta,add,credit in details[k]['alt']:
                assert focus!=target
                route=log[k,uid,src,focus]
                want=0 if label=='direct' or route>2 else add*86//100 if eta==1 and route==2 else add
                assert credit==want
                t['reads']+=1
                if add!=want:t['less']+=1
        assert subset==set(k[0] for k in log)
        results[label]={'summary':dict(t),'decision':changed,'bill':digest(p)}
    return results


if __name__=="__main__":
    print(json.dumps(run(Path(sys.argv[1])),indent=1,sort_keys=True))
