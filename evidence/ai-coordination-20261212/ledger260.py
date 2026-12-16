"""Independent inventory replay of planned moves, before first forecast attrition."""
from collections import Counter,defaultdict,namedtuple
from pathlib import Path
from hashlib import sha256
import csv
import json
import sys
if not __debug__:raise RuntimeError("assertions required")

Item=namedtuple('Item','uid s k h cap land art navy equip iso')
Move=namedtuple('Move','s mission target k uid origin part h eta add land own able')
Line=namedtuple('Line','s k hp count iso health supply siege total eligible extra')


def initial(held):
    h=sum(a.h for a in held)
    n=len(held)
    cap=sum(a.cap for a in held)
    iso=sum(a.iso for a in held)
    return n,iso,max(100,h*1000//cap)if n else 1000,100-iso*80//max(n,1)


def price(a,h,carry=True):
    return (h+(h//4 if a.equip and carry else 0)) if a.art else h//2 if a.navy else 0


def source(rows):
    k=None
    open_batch=False
    data={}
    for line in rows:
        name,ev,*raw=line.strip('\r\n').split('\t')
        if name!=k:
            assert not open_batch
            k=name
            data={'k':k,'line':{},'actor':{},'memo':set()}
        if ev=='L':
            s=Line(*map(int,raw))
            data['line'][s.s,s.k]=s
        elif ev=='I':
            i=Item(*map(int,raw))
            assert i.uid>0 and i.uid not in data['actor']
            data['actor'][i.uid]=i
        elif ev=='B':
            assert not open_batch
            open_batch=True
            tr=[]
            payments={}
            post={}
        elif ev=='P':
            s,j,n=map(int,raw)
            assert open_batch and (s,j)not in payments
            payments[s,j]=n
        elif ev=='V':
            assert open_batch
            tr.append(Move(*map(int,raw)))
        elif ev=='Z':
            assert open_batch
            z=Line(*map(int,raw))
            post[z.s,z.k]=z
        elif ev=='E':
            assert open_batch and post.keys()==data['line'].keys()
            open_batch=False
            key=tuple(tr),tuple(sorted(payments.items())),tuple(post.values())
            once=key not in data['memo']
            data['memo'].add(key)
            yield data,tr,payments,post,once
    assert not open_batch


def reconstruct(data,moves,payments,post):
    before=data['line']
    people=data['actor']
    m=defaultdict(list)
    state={u:(a.s,a.k,a.h)for u,a in people.items()}
    add=Counter()
    eligible=Counter()
    active=set()
    change=Counter()
    participants=set()
    source_only=set()
    incoming=set()
    for t in moves:
        assert t.uid not in active
        active.add(t.uid)
        owner=people[t.uid]
        assert (owner.s,owner.k,owner.h,owner.land)==(t.origin,t.part,t.h,t.land)
        assert t.eta>=1 and t.add==t.h*(40 if t.eta>=99 else max(55,100-14*(t.eta-1)))//100
        if (t.s,t.k)==(t.origin,t.part):
            bonus=min(10,t.add//25)
            add[t.s,t.k]+=bonus
            eligible[t.s]+=bonus*t.land
            continue
        participants.update(((t.s,t.k),(t.origin,t.part)))
        incoming.add((t.s,t.k))
        source_only.add((t.origin,t.part))
        state[t.uid]=t.s,t.k,t.add
        change['transfer']+=1
        change['late']+=int(t.eta!=1)
        change['same_s']+=int(t.s==t.origin)
        change['typed']+=int(t.s==t.origin and t.land and t.add!=t.h)
        change['tagged']+=int(owner.iso)
        change['equipment']+=int(owner.art and owner.equip)
    by=defaultdict(list)
    for uid,o in people.items():
        s,k,h=state[uid]
        by[s,k].append((o,h))
        m[o.s,o.k].append(o)
    sectors=defaultdict(list)
    for (s,k),line in before.items():sectors[s].append(k)
    after={}
    for s,idx in sectors.items():
        init=before[s,0]
        h=sum(a.h for i in idx for a in m[s,i])
        e=sum(a.h for i in idx for a in m[s,i] if a.land)
        hidden=init.total-h
        assert 0<=init.eligible-e<=hidden
        change['excluded']+=int(hidden>0)
        land=sum(d for i in idx for a,d in by[s,i]if a.land)+init.eligible-e
        uplift=eligible[s]
        boost=sum(payments.get((s,i),0)for i in idx)
        came=sum(t.h-t.add for t in moves if t.s==t.origin==s and t.part!=t.k and t.land)
        legacy=land+uplift+came
        legacy+=boost if legacy>0 or not init.extra else 0
        expected=land
        received=post[s,0].eligible
        change['capability']+=int((received>0)!=(land>0))
        change['ledger']+=int(received!=expected)
        change['land_more']+=int(received>post[s,0].total)
        change['beyond']+=int(received>post[s,0].total and not hidden)
        change['paid_empty']+=int(legacy>0 and not land)
        change['difference']+=int(legacy!=expected)
        for i in idx:
            b=before[s,i]
            p=post[s,i]
            original=m[s,i]
            assert (b.count,b.iso,b.health,b.supply)==initial(original)
            assert b.hp==sum(a.h for a in original) and b.siege==sum(price(a,a.h)for a in original)
            q=by[s,i]
            assert p.hp==sum(z for a,z in q)+add[s,i]+payments.get((s,i),0)
            assert p.eligible==received
            quantity,iso,health,supply=initial([a for a,d in q])
            quoted=sum(price(a,d)for a,d in q)
            change['lines']+=1
            change['moved_lines']+=int((s,i)in participants)
            change['count']+=int(p.count!=quantity)
            change['flag']+=int(p.iso!=iso)
            change['health']+=int(p.health!=health)
            change['supply']+=int(p.supply!=supply)
            change['siege']+=int(p.siege!=quoted)
            change['health_solo_source']+=int(p.health!=health and (s,i)in source_only-incoming)
            change['health_full']+=int(p.health!=health and all(t.eta==1 for t in moves if
                                        (t.s,t.k)!=(t.origin,t.part) and (s,i)in ((t.s,t.k),(t.origin,t.part))))
            change['all_full']+=int((s,i)in participants and all(t.eta==1 for t in moves if
                                        (t.s,t.k)!=(t.origin,t.part) and (s,i)in ((t.s,t.k),(t.origin,t.part))))
            after[s,i]=(quantity,iso,health,supply,quoted,expected,land,legacy)
    return change,after



def sha(p):return sha256(p.read_bytes()).hexdigest()


def digest(p):
    stat=json.loads(Path(str(p)+'.bill').read_text('utf8'))
    assert stat['sha']==sha(p)and stat['code']==0 and stat['peak']>0 and stat['ns']>0
    assert Path(str(p)+'.stderr').read_text('utf8').split()==['peak',str(stat['peak'])]
    stat['logs']=sha(p.with_suffix('.parts'))
    return stat


def events(path,mode):
    gross,distinct=Counter(),Counter()
    cuts=defaultdict(Counter)
    with path.open(encoding="utf8")as rows:
        for data,tr,pm,post,once in source(rows):
            change,est=reconstruct(data,tr,pm,post)
            for (s,i),row in est.items():
                p=post[s,i]
                assert row[7 if not mode else 6]==p.eligible,(data['k'],s,i,p,row)
                assert p.eligible>=0
                if mode:assert p.eligible<=p.total
                before=data['line'][s,i]
                assert p.extra==p.count
                assert (before.count,before.iso,before.health,before.supply)==(p.count,p.iso,p.health,p.supply)
            change['plans']+=1
            gross.update(change)
            if once:
                distinct.update(change)
                cuts[data['k']].update(change)
    return [dict(gross),dict(distinct),dict(Counter({k:sum(v[k]>0 for v in cuts.values())for k in gross}))]


def traces(f):
    with f.open(encoding="utf8")as stream:
        for row in csv.DictReader(stream,delimiter='\t'):
            row.pop("ns")
            yield row


def audit(x,previous):
    out={}
    known=set()
    for label in ("audit","fresh","held","core"):
        file=label+".tsv"
        a,b=x/'base'/file,x/'eligible'/file
        item={'traces':[digest(f)for f in (a,b)]}
        checks=Counter()
        examples=[]
        for ref,p,q in zip(traces(previous/'bound'/file),traces(a),traces(b),strict=True):
            assert ref==p and p['input']==q['input']and p['rng0']==q['rng0']
            assert p['input'] not in known
            known.add(p['input'])
            checks['cuts']+=1
            for n in p:
                if p[n]!=q[n]:checks[n]+=1
            if p!=q:examples.append(p['key'])
            for tag,record in (('old',p),('new',q)):
                paid=int(record['nodes'])
                assert 0<=paid<=96
                checks[tag+'_paid']+=paid
        item['comparison']=dict(checks)
        item['difference']=examples
        item['old']=events(a.with_suffix('.parts'),False)
        item['new']=events(b.with_suffix('.parts'),True)
        out[label]=item
    return out


if __name__=="__main__":
    print(json.dumps(audit(*map(Path,sys.argv[1:])),sort_keys=True,indent=1))
