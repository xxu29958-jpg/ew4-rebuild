"""Check the two ledgers from the same inputs. Offline, no game or save needed."""
from collections import Counter
import json
from pathlib import Path

def ledger(r):
    rows=r['events']
    assert sum(e[3] for e in rows)==r['paid']<=96
    assert sum(c[2] for c in r['candidates'])==r['paid']
    assert [c[0] for c in r['candidates'] if c[-1]]==[r['choice']]
    assert r['screen']==sum(e[3]for e in rows if e[0]==0)
    assert r['deep']==sum(e[3]for e in rows if e[0]==3)
    assert all(e[3]>=0 and e[9]>=0 and (not e[9] or e[0]==4 and e[4]==0) for e in rows)
    complete=[]
    partial=[]
    voters=[]
    for phase,draw,width,done in r['panels']:
        tests=[e for e in rows if (e[0],e[2])==(phase,draw)]
        assert phase in (3,4) and done in (0,1) and len(tests)<=width
        if done:
            assert not partial and len(tests)==width and all(e[6]for e in tests)
            complete.append([phase,draw,width,1])
            if phase==4:
                assert width==r['finals'] and draw==len(voters)
                voters.append([e[1]for e in tests])
        else:
            partial.append(tests)
    assert len(partial)<=1 and len(voters)==r['draws']>0
    assert all(x==voters[0] for x in voters)
    return complete,sum(map(len,partial))

def compare(x):
    a,b=x['before'],x['after']
    old,part=ledger(a)
    new,tail=ledger(b)
    assert new[:len(old)]==old
    for field in ('screen','deep','finals'):assert a[field]==b[field]
    for s,t in zip(a['candidates'],b['candidates'],strict=True):
        assert s[:2]==t[:2] and t[3]>=s[3] and t[4]>=s[4] and t[5]>=s[5]
    full=len(a['events'])-part
    saved=0
    for i,(u,v) in enumerate(zip(a['events'][:full],b['events'][:full],strict=True)):
        assert u[:3]==v[:3] and u[4:9]==v[4:9] and u[6] and not u[9]
        assert u[3]-v[3]==v[9],(x['group'],x['index'],i,u,v)
        saved+=v[9]
    tied=a['draws']==b['draws']
    if tied:
        assert a['choice']==b['choice']
        assert [s[6]for s in a['candidates']]==[s[6]for s in b['candidates']]
    hits=sum(v[9]for v in b['events'])
    if x['control']:assert a==b and hits==0
    return Counter(inputs=1,controls=int(x['control']),prefix=full,hits=hits,existing=saved,
                   old=a['draws'],new=b['draws'],longer=int(not tied),changed=int(a['choice']!=b['choice']),
                   before=a['paid'],after=b['paid'],maximal=int(b['paid']==96),newcuts=int(tail>0),
                   oldcuts=int(part>0),aliases=sum(e[4]==4 for e in b['events']),
                   early_leaf=sum(e[8]for e in b['events'][:full]),extra_leaf=sum(e[8]for e in b['events'][full:]))
def summary(source):
    results={}
    seen=set()
    distinct=set()
    for line in source:
        x=json.loads(line)
        key=(x['group'],x['index'])
        assert key not in seen
        seen.add(key)
        counts=compare(x)
        for label in [x['group'],'total']+([] if x['info'] in distinct else ['first_per_info']):
            results.setdefault(label,Counter()).update(counts)
        distinct.add(x['info'])
    return {k:dict(v) for k,v in results.items()}

if __name__=="__main__":
    if not __debug__:raise RuntimeError('assertions required')
    base=Path(__file__).resolve().parent
    with (base/'observed215.jsonl').open(encoding='utf8')as source:
        result=summary(source)
    import hashlib,math,statistics
    evidence=json.loads((base/'paired215.json').read_text('utf8'))
    assert result==evidence['paired']
    for name,digest in evidence['sha'].items():
        assert hashlib.sha256((base/name).read_bytes().replace(b'\r\n',b'\n')).hexdigest()==digest
    ids=None
    for label in ('before','after'):
        records=[r.split(',')for r in evidence['timings'][label]]
        keys=[s[0]for s in records]
        if ids is not None:assert keys==ids
        assert len(set(keys))==len(keys)==result['total']['inputs']
        ids=keys
        ms=sorted(int(r[1])*1e-6 for r in records)
        peak=max(int(r[3])for r in records)/1048576
        print(label,'median, p95, total ms, peak MiB',
              tuple(round(x,3)for x in (statistics.median(ms),ms[math.ceil(.95*len(ms))-1],sum(ms),peak)))
    for phase,val in evidence['holdout'].items():
        raw=val['delivery']
        future=val['future']
        assert raw['rounds_1']>=raw['rounds_0'] and not raw['lost_rounds']
        assert raw['groups']==val['blocks']==val['poststate']['panels']
        assert raw['winner_changed']==future['changed']==future['positive']+future['negative']+future['even']
        assert raw['groups']==future['changed']+future['unchanged']
        assert future['net']==future['old_loss_on_changes']-future['new_loss_on_changes']
    print(json.dumps(result,sort_keys=True))
