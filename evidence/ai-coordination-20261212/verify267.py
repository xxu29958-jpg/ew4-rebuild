"""Reconcile the common paid draws, actual costs, controller differences and results."""
from collections import Counter
from copy import deepcopy
from pathlib import Path
import hashlib,json,sys
if not __debug__:raise RuntimeError('assertions required')
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from audit267 import run,intersect,risk
from oracle267 import lookup,exposed


def verify(data):
    old,new=data['totals']
    sample=data['sample']
    assert len(sample)==7
    for key,t in zip(('before','after'),(old,new)):
        counts=Counter()
        for v in sample.values():
            sig=v[key]
            b=sig['bill']
            assert b['code']==0 and min(b['peak'],b['ns'],b['stderr'])>0
            n=sig['n']
            counts.update(n)
            assert n['paid']<=n['P']*96 and n['choke']<=n['changed']<=n['lookups']
            assert n['width']<=n['changed'] and n['warm']+n['miss']==n['lookups']
            assert n['with_change']<=n['with_redirect']<=n['P'] and n['steps']<=n['miss']*8
        counts['max_entries']=max(v[key]['n']['max_entries']for v in sample.values())
        assert dict(counts)==t
        assert [t[k]for k in ['P','C','miss','max_entries']]==[221,1803,261,7]
    assert [old[k] for k in ('advance','lookups','changed','rings','paid','ticks')]==[9502,1455,1399,2861,18119,9536]
    assert [new[k] for k in ('advance','lookups','changed','rings','paid','ticks')]==[9333,1476,1413,2837,18121,9570]
    first=sample['seat']
    assert first['before']['n']['paid']==3533 and first['after']['n']['paid']==3536
    total=Counter()
    for z in first['rows']:
        p=z['n']
        total.update(p)
        total.update(common_labels=1,value_pulses=int(bool(p['value'])),exposure_pulses=int(bool(p['exposure'])))
        assert all(0<=q<=96 for q in z['paid']) and p['paid_delta']==z['paid'][1]-z['paid'][0]
        assert p['action']==p['winner']==int(z['picked'][0]!=z['picked'][1])
        assert p['roster']==p['label']==p['admissible']==p['plan']==p['size']==p['wide']==0
        assert z['size'][0]==z['size'][1] and p['first_affected']==bool(z['first'])
        if z['first']:
            j,axis,r,l,h=z['first']
            assert l!=h and axis[:2]!=axis[2:] and r[:2]==z['seat']and r[4]!=r[5]and j>=0
            assert p['isolated']==p['reads']==p['backed']==1
    assert dict(total)==first['delta'] and len(first['rows'])==38
    assert [total[k]for k in ('reads','exposure_pulses','winner','value')]==[34,13,4,76]
    assert first['same_files']==41 and len(data['changed'])==4
    assert len(data['pairs'])==len({q['initial']for q in data['pairs'].values()})==8
    count=0
    for k,p in data['pairs'].items():
        a,b=p['before'],p['after']
        assert a['normal']==b['normal']and a['seed']==b['seed'] and a['player']==b['player']
        assert a['actor']==b['actor'] and a['stock'][0]==b['stock'][0] and a['end']!=b['end']
        assert (a['normal']!=p['initial'])==(k=='alt201')
        assert a['global_mode']==b['global_mode']==int(k!='alt201')
        assert p['fork'][1]!=p['fork'][2] and p['fork'][1][1]==p['fork'][2][1]
        assert set(p['opponents'])==set(a['direct'])|set(b['direct'])
        for v in (a,b):
            assert len(v['stock'])==5 and v['steps']>0 and v['costs']['code']==0
            assert v['sum']==[sum(q[m]for q in v['direct'].values())for m in ('lost','dealt')]
            count+=v['steps']
        if k not in data['changed']:
            assert sample[k]['fork']==p['fork']and not sample[k]['end_equal']
            continue
        bill=data['changed'][k]
        z=first['rows'][bill['label']]
        assert z['n']['action'] and z['seat']==p['fork'][1][:2][::-1]
        q,r=deepcopy(bill['pay'])
        for i,side in enumerate((q,r)):
            for field in ('rules','values'):
                side[field]={int(j):v for j,v in side[field].items()}
            side['valid']=[tuple(v) for v in side['valid']]
            picked=z['picked'][i]
            assert picked in side['finals']
            assert sum(v[5]for v in side['trials'])==z['paid'][i]
            assert risk(side['values'][picked],side['rules'][picked])[0]==z['selected'][i][3]
            for item,values in side['values'].items():
                assert values==[v[3]for v in side['trials']if v[0]==side['basis'] and v[1]==item and v[4]and
                                (side['basis']==2 or (v[0],v[2])in side['valid'])]
        assert intersect(q,r)==bill['common']
        for i in (0,1):
            scores=sorted((row[2+i],row[0])for row in bill['common'])
            assert scores[-1][1]==z['picked'][i]and scores[-2][0]<scores[-1][0]
        if not z['n']['exposure']:
            assert [v[:3]+v[4:]for v in q['trials']]==[v[:3]+v[4:]for v in r['trials']]
    assert count==50931
    assert data['sizes']==[[232,304,1080,992,56,120,8,1,1699205,1699193],
                           [240,312,1096,1008,56,144,8,1,1699205,1699193]]
    assert data['binaries']['keep']!=data['binaries']['take']
    assert sample['late220']['end_equal']and sample['late700']['end_equal']


def mutants(d):
    n=0
    def reject(operation):
        try:operation()
        except AssertionError:return 1
        raise RuntimeError('bad evidence accepted')
    def bad(*path):
        q=deepcopy(d)
        v=q
        for key in path[:-2]:v=v[key]
        v[path[-2]]=path[-1]
        return reject(lambda:verify(q))
    n+=bad('sample','seat','delta','paid',777)+bad('totals',0,'rings',1)
    n+=bad('sample','seat','rows',0,'paid',0,97)+bad('sizes',1,0,232)
    n+=bad('pairs','alt201','before','global_mode',1)+bad('pairs','early11','after','sum',0,0)
    n+=bad('changed','alt104','common',0,3,15)+bad('changed','alt454','pay',1,'values','5',0,24)
    n+=bad('changed','alt119','pay',0,'rules','9',1,99)+bad('changed','alt201','pay',0,'trials',3,4,0)
    n+=reject(lambda:exposed([8,0,1,0,2,0,0,0,0,0,90]+[-1]*6))
    t=[4,1,2,0,2,3,4,1]
    c={(4,4,3):((20,5),Counter(rings=2))}
    for s in ('A 1 1 0 0 1 9 5 20 6 0','A 1 1 0 0 1 9 5 20 5 1','A 1 1 0 0 0 9 5 20 5 0'):
        n+=reject(lambda:lookup(iter([s]),t,c,1,False,Counter()))
    return n


if __name__=='__main__':
    f=here/'axes267.json'
    d=json.loads(f.read_text('utf8'))
    verify(d)
    assert hashlib.sha256(f.read_text('utf8').encode()).hexdigest()=='fa48f98e00944cdcb17f7c3b8ee185bbac3554ee4c440d1cf9a6044337d7648d'
    print('verified approach evidence, rejected',mutants(d))
    if len(sys.argv)>1:
        assert run(Path(sys.argv[1]).resolve())==d
        print('reconstructed on private input')
