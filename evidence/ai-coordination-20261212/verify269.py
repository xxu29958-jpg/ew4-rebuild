"""Exact stream certificate. Recompute every distinct old input and both trace bills."""
from collections import Counter
from copy import deepcopy
from pathlib import Path
from statistics import median
import hashlib,json,sys
if not __debug__:raise RuntimeError("assertions required")
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from audit267 import charged,controller,sha
mask=(1<<64)-1

def ledger(d,name):
    for l in (d/(name+'.out.stderr')).read_bytes().splitlines():
        if l[:2]==b'D ':yield l
        if l[:2]==b'R ':
            items=l.split()
            yield b'R '+items[2]+b' '+items[3]


def direct(prefix,blob):
    h=prefix
    for v in blob:h=(h^(v+0x9e3779b97f4a7c15+(h<<6)+(h>>2)))&mask
    return h


def measured(q):
    lines=q['output'].splitlines()
    assert list(map(int,lines[0].split()))==[q['counts']['maps'],q['counts']['parts'],40]
    assert len(lines)==27
    series=[]
    for rep in range(-1,12):
        costs={}
        for j in (0,1):
            index,memo,ns,value=map(int,lines[3+2*rep+j].split())
            assert index==rep and memo==int(j!=(rep+1)%2)
            assert ns>0 and value==q['check']
            if rep>=0:costs[memo]=ns
        if rep>=0:series.append([costs[0],costs[1]])
    gross=[b-a for a,b in series]
    return dict(repeats=len(series),median_ns=[median(z)for z in zip(*series)],
                wins=sum(k<0 for k in gross),median_pair_pct=round(100*median((a-b)/a for a,b in series),4),
                fastest=round(100*max((a-b)/a for a,b in series),4),
                slowest=round(100*min((a-b)/a for a,b in series),4))


def actual(x,name):
    base=x.parent/'reveal268/readback'/(name+'.out')
    d=x/'probe'
    run=d/base.name
    times=d/(name+'.time')
    source=d/(name+'.in')
    assert source.read_bytes()==b''.join(v+b'\n'for v in ledger(d,name))
    costs=[charged(v)for v in (base,run,times)]
    assert base.read_bytes()==run.read_bytes()
    game=controller(run)
    def panels(v):
        return [l for l in v.with_suffix('.out.stderr').read_bytes().splitlines() if l[:2]in (b'P ',b'C ')]
    p=panels(base)
    assert panels(run)==p
    c=Counter(steps=sum(len(v['ticks'])for v in game.values()),
              commands=sum(len(v['actions'])for v in game.values()))
    total=0
    for line in p:
        if line.startswith(b'P '):
            budget,paid=map(int,line.split()[3:5])
            assert paid<=budget==96
            c.update(roots=1,nodes=paid)
        else:c.update(menu=1)
    data=b''
    last=None
    expect=None
    scans={}
    view=0
    order=[]
    for raw in run.with_suffix('.out.stderr').read_bytes().splitlines():
        tag,*row=raw.split()
        if tag==b'@':
            assert expect is None
            order.append(row[0].decode())
            c.update(starts=1)
        elif tag==b'D':
            data=bytes.fromhex(row[0].decode())
            assert data and (last is None or data!=last[0])
            c.update(maps=1,copied=len(data))
        elif tag==b'S':
            tick,country,turn,hit,same=map(int,row)
            assert view+1==tick and hit in (0,1) and same==1 and expect is None
            assert country==game[order[-1]]['who'][0]and turn==game[order[-1]]['who'][1]
            view=tick
            c.update(views=1,view_hits=hit)
        elif tag==b'R':
            tick,seed,a,b,size,same,hit=map(int,row)
            assert tick==view and expect is None and len(data)==size>0
            assert same==int(last is not None and data==last[0])
            assert hit==int(last==(data,seed))
            last=(data,seed)
            if last not in scans:scans[last]=direct(seed,data)
            assert a==b==scans[last]
            total=(total*31+a)&mask
            c.update(parts=1,part_hits=hit,bytes=size,avoided=hit*size,compared=same*size,
                     seed_reset=same-hit)
            expect=(view,hit)
        elif tag==b'B':
            tick,hit,same=map(int,row)
            assert expect and tick==expect[0]and hit in (0,1)and same==1
            c.update(beliefs=1,belief_hits=hit,fold_only=expect[1]*(1-hit),
                     whole_only=hit*(1-expect[1]))
            expect=None
        else:assert tag in (b'P',b'C')
    assert expect is None and order==list(game)
    c.update(distinct=len(scans))
    q=dict(counts=c,output=times.read_text('ascii'),check=total,costs=costs,
           fingerprints=[sha(source),hashlib.sha256(b'\n'.join(p)).hexdigest()])
    q['time']=measured(q)
    return q


def reconstruct(x):return {k:actual(x,k)for k in ('pilot','hold')}


def verify(data):
    refs=json.loads((here/'reports268.json').read_bytes())
    for k in ('pilot','hold'):
        q=data[k]
        tie=refs[k]['aggregate'][0]
        c=q['counts']
        for name in ('starts','steps','commands','roots'):
            assert tie[name]==c[name]
        assert c['nodes']==tie['paid'] and c['menu']==tie['nominees']
        assert c['parts']==c['beliefs']<=c['views'] and c['parts']>=c['distinct']>0
        assert c['part_hits']+c['seed_reset']+c['maps']==c['parts']
        assert c['part_hits']-c['fold_only']==c['belief_hits']-c['whole_only']>=0
        assert c['part_hits']<=c['views'] and c['view_hits']<=c['views']
        assert c['maps']==1
        assert c['bytes']==32400*c['parts']==c['avoided']+32400*(c['maps']+c['seed_reset'])
        assert c['compared']==c['bytes']-c['copied']==32400*(c['parts']-c['maps'])
        assert q['time']==measured(q)
        base,trial,timing=q['costs']
        assert base==refs[k]['costs'][0]and base['sha']==trial['sha']
        assert all(t['code']==0 and t['peak']>0 and t['ns']>0 for t in (base,trial,timing))
        assert timing['stderr']==0
        assert timing['sha'] in [hashlib.sha256(q['output'].replace('\n',end).encode()).hexdigest()
                                 for end in ('\n','\r\n')]


def tamper(d):
    fields=['counts.parts','counts.nodes','counts.steps','counts.seed_reset','counts.fold_only',
            'counts.avoided','counts.compared','time.median_pair_pct','check','costs.1.sha','output']
    for path in fields:
        copy=deepcopy(d)
        target=copy['hold']
        *prefix,key=path.split('.')
        for k in prefix:target=target[int(k)if k.isdigit()else k]
        target[key]=target[key]+('1' if type(target[key])is str else 1)
        try:verify(copy)
        except (AssertionError,ValueError):continue
        raise AssertionError(path)
    return len(fields)


if __name__=='__main__':
    d=json.loads((here/'regions269.json').read_bytes())
    verify(d)
    if len(sys.argv)==2:assert d==reconstruct(Path(sys.argv[1]))
    else:assert len(sys.argv)==1
    print('verified typed consumers, budget and paired geographic fold timings, rejected',tamper(d))
