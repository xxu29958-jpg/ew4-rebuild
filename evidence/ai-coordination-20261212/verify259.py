"""Public invariants. Pass the sealed observation directory to independently rebuild all totals."""
from collections import Counter
from pathlib import Path
import json
import subprocess
import sys

if not __debug__:raise RuntimeError("assertions required")
root=Path(__file__).resolve().parent
data=json.loads((root/"transfers259.json").read_text("utf8"))
if len(sys.argv)>1:
    raw=subprocess.check_output([sys.executable,"-I","-B","-S","-X","utf8",root/"audit259.py",sys.argv[1]])
    assert json.loads(raw)==data

s=Counter()
for v in data['groups'].values():
    assert v['old_nodes']<=96*v['cuts'] and v['new_nodes']<=96*v['cuts']
    assert 0<=v.get('saved',0)<=v.get('plans',0)<=v['changed_facts']<=v['cuts']
    s.update(v)
assert [s[k]for k in 'cuts sectors split promoted stale changed_facts distance value prior'.split()]==[817,2488,468,69,68,64,63,59,7]
assert [s[k]for k in 'uses march march_cuts plans slots saved command'.split()]==[1572,1102,35,35,9,8,2]
assert s['old_nodes']==72113 and s['new_nodes']==72131 and s['old_commands']==s['new_commands']==750
assert s['new_roots']==s['old_roots']-1==7465
assert s['pools']==1 and list(data['exposure'].values())==[[11,10,10,10,1]]
counts=[v['count'] for k,v in sorted(data['subset'].items())]
assert all(v['cuts']==65 and 0<v['count']['spent']<=65*96 for v in data['subset'].values())
assert [v['old_settled'] for v in counts]==[0,8,0,0,8]
assert counts[1]['new_plans']==1 and counts[2]['old_plans']==0 and counts[3]['old_plans']==1
assert counts[4]['new_plans']==0 and counts[4]['old_plans']==35
n=Counter()
for k,c in data['applied'].items():
    a,b=c['log']
    assert (a['seed'],a['advisor'],a['initial'],a['first'][5])==(b['seed'],b['advisor'],b['initial'],b['first'][5])
    assert a['final']!=b['final'] and a['commands']!=b['commands'] and c['difference'][1]!=c['difference'][2]
    assert a['first'][-1]==0 and b['first'][-1]==1 and c['old']!=c['new']
    assert (c['difference'][0]==1)==(c['action'][0]!=c['action'][1])
    for v in (a,b):
        assert v['seat']==2 and v['round']==c['round']+8 and v['nodes']<=96*v['reviews']
        z=v['states'][str(c['actor'])]
        assert len(z['cuts'])==4
        n[z['country']]+=1
        n.update({q:v[q]for q in ('steps','reviews','nodes')})
assert n['chi']==12 and n['pru']==4 and len(data['applied'])==8
print("259",s['old_nodes'],s['new_nodes'],dict(n))
