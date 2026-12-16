"""Verify public totals. Optional private root rebuilds all 890 pairs and both live probes."""
from collections import Counter
from hashlib import sha256
from pathlib import Path
import sys
import json
if not __debug__:raise RuntimeError("assertions required")
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
import audit261
import close261

raw=(here/'sites261.json').read_bytes()
assert sha256(raw.replace(b'\r\n',b'\n')).hexdigest()=='f5e5348ff88e5ee2d7cb8ca8e8da5bc86fb1954261405996497687a1598e5eff'
record=json.loads(raw)
obs=record['site']
if len(sys.argv)>1:
    source=Path(sys.argv[1])
    copy=dict(site=audit261.run(source),play=close261.outcomes(source))
    assert json.loads(json.dumps(copy))==record
    for mode in ('ON','OFF'):
        assert '100% tests passed, 0 tests failed out of 39' in (source/(mode+'-post-tests.log')).read_text()
    p=source/'partner'
    assert len({audit261.sha(p/(x+'.log')) for x in ('refresh253','target255','mass260','sites261')})==1
    assert audit261.sha(p/'sites261.log')!=audit261.sha(p/'funds251.log')
    masks={}
    for line in (p/'split.txt').read_text().splitlines():
        if line.startswith('T '):active=int(line.split()[1])
        if line.startswith('R 1 0 '):masks[active]=list(map(int,line.split()[3:5]))
    assert masks=={i:[6 if i&2 else 8,29]for i in range(4)}

group=[obs[n]for n in ('audit','fresh','held','core','alt')]
assert [g['comparison']['cuts']for g in group]==[456,195,102,64,73]
assert [obs['sample'][n]for n in ('candidate','blocked','selected')]==[490,24,73]
assert sum((Counter(p['comparison']) for p in group),Counter())==Counter(cuts=890,base=78419,result=78419,plans=1)
assert sum((p['different'] for p in group),[])==['alt114']
assert sum((p['effects']for p in group),[])==[['alt114',6,7434,9810,168,0,0,'140','156']]
stats=sum((Counter(v['measure'])for v in group),Counter())
assert stats['anchor_reads']==stats['wrong_price']==2135 and stats['impact']==95
assert stats['different_anchor']==23 and stats['pressure']==275 and stats['read']==25372
assert stats['relief']==1858 and stats['off_target']==220 and stats['coverage_delta']==222
assert [stats[k]for k in ('probes_per_arm','capped','excluded','caps_dedup','caps_states')]==[117,42,28,6,4]
assert [stats[k]for k in ('unconfirmed','unconfirmed_keys','matched_restore','untagged_restore','link','split_link','link_not_primary')]==[74,9,251,13,12,3,0]
assert obs['route_keys']==dict(no_route=10,records=35)
for n,a,b in (('observed',3,0),('direct',7,2)):
    v=Counter(obs[n]['summary'])
    assert v['base']==v['result']==1409 and v['cuts']==16 and v['plans']==a
    assert v['choice']==v['settled']==b==len(obs[n]['decision'])and not v['command']
assert {u for u,b,c in obs['direct']['decision']}==record['play'].keys()=={'nr36_2','alt35'}
totals=Counter()
for k,t in record['play'].items():
    assert t['seat']==2 and t['round']==36 and t['first_change']==[4,[1,2,6166,6382,-1,0],[1,2,5513,5299,-1,0]]
    a,b=t['log']
    assert [a[q]for q in ('seed','advisor','initial','seat')]==[b[q]for q in ('seed','advisor','initial','seat')]
    assert a['first'][5]==b['first'][5]and a['first'][3:5]==[7,95] and b['first'][3:5]==[5,95]
    assert [a['first'][-1],b['first'][-1]]==[0,1]
    assert a['final']!=b['final']
    assert len(t['relief'])==4 and sum(y[-2]for y in t['relief'])==327 and sum(y[-1]for y in t['relief'])==233
    assert sum(y[-1]for y in t['relief'] if y[6]<=2)==94
    for v in (a,b):
        assert v['round']==44 and v['nodes']<=96*v['reviews']
        assert all(u[0]!=6806 for row in v['first_transfer']if row[0]in {y[1]for y in t['relief']}for u in row[1:5]if u)
        assert not any(row[1]<=37 for row in v['proximity'])
        assert v['loss']==sum((Counter(q) for q in v['contacts'].values()),Counter())
        totals.update({q:v[q]for q in ('steps','reviews','nodes','confirmed')})
    assert (b['loss']['paid']<a['loss']['paid'])==(k=='alt35')
assert totals==Counter(steps=62731,reviews=984,nodes=92553,confirmed=820)
print('261 OK. Sites, capped credits, alternate contracts, same-state transfers and outcomes')
