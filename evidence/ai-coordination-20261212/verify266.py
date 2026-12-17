"""Checks for consumer projections, unchanged menus and fixed tactical runs."""
from copy import deepcopy
from pathlib import Path
import hashlib,json,sys
if not __debug__:raise RuntimeError('assertions required')
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from audit266 import run,summary


def verify(d):
    first=d['cases']['seat']
    old,projected=d['coverage']
    assert d['proof']['sha']==first['bills'][0]['sha']
    assert d['check']['checked']==3210 and len(d['check']['missing'])==18
    assert all(row[0]!='algorithms/bayesian.hpp'for row in d['check']['missing'])
    f,u,w=(first['calls'][k]for k in 'FUW')
    assert [f,u,w]==[8813,82,77]
    assert f+u+w==old['inputs']==projected['inputs']==8972
    assert old['dot']==old['products']==5*(f+u+w) and old['mean']==0
    assert projected['dot']==4*f+2*u+w and projected['mean']==u
    assert projected['products']==projected['dot']-u
    assert old['dot']-projected['dot']==9367
    assert d['binaries']['whole'].keys()==d['binaries']['asked'].keys()
    assert all(v!=d['binaries']['asked'][k] for k,v in d['binaries']['whole'].items())
    assert len(d['cases'])==7 and len({v['files']['initial.ew4save']for v in d['cases'].values()if 'files'in v})==6
    for k,q in d['cases'].items():
        p,r=q['bills']
        assert p['code']==r['code']==0 and p['sha']==r['sha'] and p['err']==r['err'] and p['stderr']==r['stderr']>0
        assert min(p['peak'],r['peak'],p['ns'],r['ns'])>0
        assert len(q['roots'])==q['calls']['P']
        assert all(cap==96 and 0<=paid<=cap and kind in (1,2) and 0<=winner<size for cap,paid,size,kind,winner in q['roots'])
        assert sum(t[1]for t in q['roots'])==q['nodes'] and sum(t[2]for t in q['roots'])==q['calls']['C']
        if k!='seat':assert len(q['files'])==17 and q['turns']>0
    assert first['nodes']==3533 and first['steps']==2754 and first['actions']==830
    total=d['total']
    assert total==summary(d)
    assert total['counts']==dict(U=320,F=36700,W=135,P=221,C=1803,actions=2457,steps=9536,nodes=18119,turns=185)
    assert total['whole']==185775 and total['selected']==147575 and total['products']==147255
    cost=d['bench']['data']
    assert len(cost)==26
    for i in range(0,len(cost),2):
        a,b=cost[i:i+2]
        assert a[0]==b[0]==i//2-1 and {a[1],b[1]}=={0,1}
        assert a[2]==b[2]==sum(total['counts'][k]for k in 'FUW')
        assert a[3]==b[3]==(4 if i else 1) and a[4]>0 and b[4]>0
        assert a[5]==b[5]==a[3]*cost[0][5]
    assert d['bench']['sizes']==[8384,60,20,8,16]


def mutations(data):
    def bad(*path):
        d=deepcopy(data)
        row=d
        for k in path[:-2]:row=row[k]
        row[path[-2]]=path[-1]
        try:verify(d)
        except AssertionError:return 1
        raise RuntimeError(('accepted',path))
    n=bad('cases','late220','bills',1,'err','0'*64)
    n+=bad('cases','early10','roots',0,0,97)+bad('cases','early12','roots',0,2,0)
    n+=bad('proof','sha','x')+bad('coverage',1,'products',35493)
    n+=bad('bench','data',1,5,100)+bad('cases','seat','nodes',3534)
    n+=bad('total','selected',147255)+bad('cases','late121','calls','F',5926)
    return n


if __name__=='__main__':
    f=here/'heads266.json'
    d=json.loads(f.read_text('utf8'))
    verify(d)
    assert hashlib.sha256(f.read_text('utf8').encode()).hexdigest()=='3b324a44b8c2b53c8c4779a33b152eac27f66c2c30101fa471259a216bacb8bc'
    print('verified prediction counters and recorded menus, rejected',mutations(d))
    if len(sys.argv)>1:
        assert run(Path(sys.argv[1]).resolve())==d
        print('reconstructed on private input')
