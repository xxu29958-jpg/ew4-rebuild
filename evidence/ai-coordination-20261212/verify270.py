"""Audit the independent sight projections and every paid game comparison."""
from collections import Counter
from pathlib import Path
from copy import deepcopy
from statistics import median
import hashlib,json,sys
if not __debug__:raise RuntimeError("assertions required")
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from audit267 import charged,controller,sha


def artificial(samples,fixed):
    lines=iter(samples.splitlines())
    stats=Counter()
    for width in (25,65,100,120):
        for wrap in (0,1):
            for partner in (8,12,24,28):
                for first in (0,1):
                    signatures={}
                    for allied in (first,1-first,1-first,first):
                        row=list(map(int,next(lines).split()))
                        assert row[:5]==[width,wrap,partner,first,allied]
                        key,extra,miss,bad,acquired,wrong,leaked=row[5:]
                        assert signatures.setdefault(allied,key)==key
                        assert 0<=extra+miss<=bad and acquired==int(width>25)
                        assert bool(bad)==(bool(first!=allied)and not fixed)
                        assert wrong==int(acquired and bool(bad))
                        assert leaked==int(wrong and allied and partner%16==12)
                        assert not extra or allied
                        assert not miss or not allied
                        stats.update(calls=1,extra=extra,missing=miss,power=bad,wrong_view=int(bool(bad)),
                                     checks=acquired,wrong_belief=wrong,leaked=leaked)
                    assert (signatures[0]!=signatures[1])==fixed
    assert next(lines,None)is None
    return dict(stats)


def reductions(a):
    assert len(a)==6 and all(len(row)==2 and min(row)>0 for row in a)
    return dict(median_drop_pct=round(100*median(1-b/c for c,b in a),4),
                faster=sum(c>b for c,b in a),median_ns=list(map(median,zip(*a))))


def actual(x,k):
    f=x/'probe'/(k+'.out')
    older=x.parent/'regions269/probe'/f.name
    assert f.read_bytes()==older.read_bytes()
    old_trace=older.with_suffix('.out.stderr').read_bytes().splitlines()
    new_trace=f.with_suffix('.out.stderr').read_bytes().splitlines()
    def receipts(trace):return [v for v in trace if v[:2]in(b'@ ',b'P ',b'C ')]
    assert receipts(old_trace)==receipts(new_trace)
    old=[v for v in old_trace if v[:2]in(b'S ',b'B ')]
    new=[b' '.join(v.split()[:6])for v in new_trace if v[:2]in(b'S ',b'B ')]
    # Same hit/miss split in the actual traces. The adversarial suite
    # separately exercises changes in the partition.
    assert old==new
    games=controller(f)
    cnt=Counter(starts=len(games),commands=sum(len(v['actions'])for v in games.values()),
                steps=sum(len(v['ticks'])for v in games.values()))
    costs=[[0,0] for _ in range(6)]
    tick=0
    it=iter(new_trace)
    for raw in it:
        tag,*row=raw.split()
        if tag==b'@':key=row[0].decode()
        elif tag==b'P':
            budget,spent=map(int,row[2:4])
            assert spent<=budget==96
            cnt.update(roots=1,nodes=spent)
        elif tag==b'C':cnt.update(menu=1)
        elif tag==b'S':
            tick+=1
            pulse,who,round_id,hit,valid,nations,similar,n,capacity,base,unit=map(int,row)
            assert [who,round_id]==games[key]['who']and pulse==tick and valid==1 and hit in (0,1)
            assert 0<=similar<=nations and 0<=n<=capacity and base==48 and unit==8
            cnt.update(views=1,view_hits=hit,tagged=int(similar>0),countries=nations,generated=n,
                       extra_prior_reads=(1-hit)*n,benchmarks=12)
            cnt['max_sources']=max(cnt['max_sources'],n)
            cnt['max_reserved']=max(cnt['max_reserved'],capacity*unit)
            for i in range(6):
                for j in range(2):
                    t,pulse,sample,arm,reuse,same,ns=next(it).split()
                    assert t==b'T'and int(pulse)==tick and int(sample)==i
                    assert int(arm)==int(j!=(tick+i)%2)
                    assert int(reuse)==hit and int(same)==1 and int(ns)>=0
                    costs[i][int(arm)]+=int(ns)
        else:
            assert tag==b'B'
            p,h,ok=map(int,row)
            assert tick==p and ok==1 and h in (0,1)
            cnt.update(beliefs=1,belief_hits=h)
    return dict(counts=cnt,ns=costs,measure=reductions(costs),bill=charged(f),
                menus=hashlib.sha256(b'\n'.join(receipts(new_trace))).hexdigest())


def reconstruct(x):
    data={}
    for k in ('old','new'):
        f=x/'check'/(k+'.out')
        lines=f.read_text('ascii')
        data[k]=dict(lines=lines,bill=charged(f),result=artificial(lines,k=='new'))
    data.update({k:actual(x,k)for k in ('pilot','hold')})
    return data


def verify(d):
    refs=json.loads((here/'regions269.json').read_bytes())
    for k in ('old','new','pilot','hold'):
        b=d[k]['bill']
        assert b['code']==0 and b['ns']>0 and b['peak']>0
        if k in ('old','new'):
            assert b['stderr']==0 and d[k]['result']==artificial(d[k]['lines'],k=='new')
            assert b['sha'] in [hashlib.sha256(d[k]['lines'].replace('\n',e).encode()).hexdigest()
                                for e in ('\r\n','\n')]
        else:
            a=d[k]['counts']
            assert b['sha']==refs[k]['costs'][1]['sha']
            for q in ('starts','commands','steps','roots','nodes','menu','views','view_hits','beliefs','belief_hits'):
                assert a[q]==refs[k]['counts'][q]
            assert 0<a['tagged']<=a['views']and a['benchmarks']==a['views']*12
            assert 0<a['extra_prior_reads']<a['generated']<=a['views']*a['max_sources']
            assert a['max_sources']*8<=a['max_reserved']
            assert reductions(d[k]['ns'])==d[k]['measure']


def tamper(d):
    fields=['old.result.wrong_view','old.result.leaked','new.lines','new.result.wrong_belief',
            'old.bill.peak','pilot.counts.views','pilot.counts.nodes','hold.counts.commands',
            'hold.counts.max_reserved','hold.bill.sha','hold.measure.faster']
    for path in fields:
        q=deepcopy(d)
        obj=q
        *keys,i=path.split('.')
        for k in keys:obj=obj[k]
        obj[i]=obj[i]+'1'if type(obj[i])is str else int(not obj[i])
        try:verify(q)
        except (AssertionError,ValueError):continue
        raise AssertionError(path)
    return len(fields)


if __name__=='__main__':
    d=json.loads((here/'sight270.json').read_bytes())
    verify(d)
    if len(sys.argv)==2:assert d==reconstruct(Path(sys.argv[1]))
    else:assert len(sys.argv)==1
    print('verified authorized sight, estimates and receipts on both cohorts, rejected',tamper(d))
