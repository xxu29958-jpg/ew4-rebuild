"""Cross-check the side affected by an intervention separately from the exposure set."""
from pathlib import Path
from collections import Counter
import sys,json,copy
from hashlib import sha256
if not __debug__:raise RuntimeError('enable assertions')
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from audit264 import build,manifest,tally


def budget(b):
    assert b.get('nodes',0)<=96*b.get('reviews',0)
    for k,v in [('eval',52),('replay',9),('second',10),('third',10)]:
        assert b['max_'+k]<=v


def fixed(item):
    cat=item['catalog']
    assert len(set(map(tuple,cat)))==len(cat)
    views=[]
    common={}
    values=[]
    for side,p in enumerate(item['fixed']):
        budget(p['spent'])
        rows=p['work']
        active={}
        prices={}
        used=set()
        for i,base,revised in rows:
            assert base>=revised and 0<=i<len(cat)
        for seq,l,r,y,z,total,b,c,potential in p['deep']:
            i,base,revised=rows[seq]
            assert seq not in used
            used.add(seq)
            assert not potential and l-r==base-revised
            assert total==[l,r][side] and (b or not y) and (c or not z)
            pair=[l,r,y,z,b,c,base,revised]
            assert pair==common.setdefault(i,pair)
            prices[i]=[l,r]
        best=max(row[side]for row in prices.values())
        assert best==item['delta']['price'][side][0]
        active={i for i,q in prices.items()if q[side]==best}
        views.append(({u[0] for u in rows},set(prices),active))
        values.append([max(q[i]for q in prices.values())for i in range(2)])
    assert values[0][0]==values[0][1] and values[1][0]>=values[1][1]
    assert len(views[0][1]&views[1][1])==item['shared']
    assert item['retention']==[[not a[2].isdisjoint(b) for b in views[1-i][:2]]for i,a in enumerate(views)]
    assert not views[0][2]&views[1][2]
    return values


def verify(d):
    assert d['sample']==manifest and d['sizes']['legacy']==d['sizes']['rest']
    assert len(d['sites'])==45 and d['baseline']['files']==442 and d['baseline']['distinct']==393
    assert d['baseline']['hit']==29 and d['after']['hit']==29 and d['pilot_shared']==18
    assert d['novel']['files']==293 and d['novel']['distinct_hit']==21
    for group in ('baseline','pilot','held','novel','against','after'):
        for v in ('raw','unique'):
            costs=d[group][v]
            budget(costs)
            assert costs['sampled']==costs['eval']+costs['replay']
            assert costs['undue']==(0 if group=='after' else costs['denied'])
            assert costs['quoted']>=costs['denied'] and not costs['real_grant']
    paired=Counter()
    for k,rows in d['receipt'].items():
        assert d['sites'][k]['before']['h']
        for i,part in enumerate(rows):
            for forecast,event in part:
                tick,slot,uid,start,dst,hp,cap,amount,change,locked,request,pressure,cool,attack,facility,age,quoted=forecast
                assert (change and facility!=255)or pressure or ((attack or cool>0)and not request)
                assert locked==bool(cool or attack)
                assert quoted==(0 if i else min(cap-hp,amount))
                paired[i,'seen']+=1
                if event:
                    assert event[0]>=tick and uid==event[2]
                    if dst==event[3]:
                        assert event[13]==0
                        paired[i,'located']+=1
    for i,label in enumerate(('against','after')):
        c=d[label]['raw']
        assert paired[i,'seen']==c["winning"] and paired[i,'located']==c['located']
    affected=[k for k,u in d['sites'].items()if 'step'in u['delta']]
    assert len(affected)==5
    assert len({(d['sites'][k]['before']['g'],d['sites'][k]['after']['g'])for k in affected})==4
    assert {k for k,a in d['sites'].items()if a['before']['f']!=a['after']['f']}==set(affected)
    matrix={k:fixed(d['sites'][k])for k in affected if 'fixed'in d['sites'][k]}
    assert len(matrix)==4
    assert sum(q[0][1]>q[1][1] for q in matrix.values())==2
    assert len({item['seed']for item in d['pairs'].values()})==3
    for k,u in d['pairs'].items():
        assert k in affected
        assert u['old']['initial']==u['new']['initial']
        assert u['old']['input']==u['new']['input']==d['sites'][k]['digest']
        assert u['old']['setup']==u['new']['setup'] and u['old']['setup'][1]==u['seed']
        assert u['old']['end']['round']==u['new']['end']['round']==d['sites'][k]['round']+4
        assert u['divergence'][0]!=u['divergence'][1]
        for arm in ('old','new'):
            p=u[arm]
            budget(p['bill'])
            assert [r[0]for r in p['position']]==list(range(32))
    totals=tally(u[s]['bill']for u in d['pairs'].values()for s in ('old','new'))
    assert totals['steps']==24418 and totals['search']==4741 and totals['nodes']==65468
    return matrix


def perturb(d):
    for change in (
        lambda r:r['after']['raw'].update(undue=1),
        lambda r:r['sites']['alt275']['fixed'][0]['deep'][0].__setitem__(1,-10000),
        lambda r:r['sites']['alt74']['before'].update(h=False),
        lambda r:r['sites']['alt154'].update(shared=0),
        lambda r:r['sites']['alt70']['fixed'][0]['spent'].update(max_second=11),
        lambda r:r['pairs']['alt70']['new'].update(initial='wrong'),
        lambda r:r['receipt']['alt74'][0][0][1].__setitem__(13,1),
    ):
        t=copy.deepcopy(d)
        change(t)
        try:verify(t)
        except AssertionError:continue
        raise AssertionError('missed mutation')


if __name__=='__main__':
    record=here/'station264.json'
    assert sha256(record.read_bytes()).hexdigest()=='921953217d228abc1239c3f730ae4a9640b442ade8048ef712b08b1582a084b1'
    d=json.loads(record.read_bytes())
    print(verify(d))
    perturb(d)
    if len(sys.argv)>1:
        assert d==build(Path(sys.argv[1]))
        print('rebuilt station, quotation and settlement checks')
