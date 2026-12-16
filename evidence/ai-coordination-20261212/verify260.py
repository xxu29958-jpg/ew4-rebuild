"""Public invariants. A local observation directory permits full independent reconstruction."""
from collections import Counter
from pathlib import Path
import json
import subprocess
import sys
if not __debug__:raise RuntimeError("enable assertions")
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
import conditional260
from ledger260 import sha

s=json.loads((here/'mass260.json').read_bytes())
if len(sys.argv)>1:
    x=Path(sys.argv[1])
    def rebuild(name,*args):
        return json.loads(subprocess.check_output([sys.executable,'-B','-I','-S','-X','utf8',here/name,x,*args]))
    assert rebuild('ledger260.py',x.parent/'transfers259')==s['balance']
    assert rebuild('rosters260.py')==s['experiment']
    for tag,bill in s['bills'].items():
        assert sha(x/tag)==bill['sha']
        assert json.loads((x/(tag+'.bill')).read_bytes())==bill
    assert [sha(x/f)for f in ('anon.in','anon.ref')]==s['control']['sha']
    assert (x/'member.res').read_text('ascii')==(x/'anon.ref').read_text('ascii')
    assert json.loads((x/'cohort-cases.json').read_bytes())==s['control']
    assert json.loads((x/'cohort-conditional.json').read_bytes())==s['conditional']

metrics=Counter()
for t in s["balance"].values():
    assert not t["difference"]
    c=t["comparison"]
    assert set(c)=={"new_paid","old_paid","cuts"} and c["new_paid"]==c["old_paid"]<=96*c["cuts"]
    metrics.update(c)
assert metrics==Counter(cuts=817,new_paid=72131,old_paid=72131)
for pos,expect in enumerate([(28492,28608,247,202),(6673,5574,48,78),(817,435,10,29)]):
    before,after=[sum((Counter(t[k][pos]) for t in s["balance"].values()),Counter()) for k in ("old","new")]
    assert tuple(before[k]for k in ("plans","transfer","capability","land_more"))==expect
    assert after["capability"]==after["land_more"]==after["ledger"]==0
    assert all(before[k]==after[k] for k in ("plans","transfer","lines","count","health","moved_lines","supply","flag"))
    if pos==0:
        assert [after[k]for k in ("lines","count","health","flag","supply","same_s","typed","late")]==[99572,18178,7595,651,1388,2027,965,9464]

for name,n in (("general",4096),("delivery",512)):
    c=s["control"][name]
    assert c["cases"]==n and c["attempted"]<=96*n
    assert 0<c["moved"]+c["reprice"]<=c["updates"]<c["attempted"]
    assert 0<c["invalid_batches"]<c["periods"]==c["invalid_batches"]+c["valid_batches"]
assert sum(s['control'][k]['columns']for k in ('general','delivery'))==502096
cond=s["conditional"]
assert cond["cases"]==1024 and cond["peak_worlds"]==64 and cond["worlds"]==21972
assert cond["subset_checks"]==cond["probe_checks"]==4641
assert cond["oracle_reverses"]==190<cond["oracle_gap"]==560
assert cond["fixed_infeasible"]==172 and cond["partial_infeasible"]==169
public=conditional260.run(range(128))
assert public["cases"]==128 and public["oracle_reverses"]>0 and public["whole_loose"]>0

experiments=s["experiment"]
for name,expect in {"joint":(435,229,14,1),"ratio":(265,225,15,1),"condition":(70,45,1,0),"supply":(70,69,5,0)}.items():
    v=experiments[name]
    t=Counter(v["summary"])
    assert (t["total"],t["plans"],t["settled"],t["command"])==expect
    assert t["choice"]==t["planned"]==t["settled"]==len(v["changes"])
    assert t["command"]==sum(i[-1]for i in v["changes"])
    assert max(t["prior"],t["readout"])<=96*t["total"]
for key,count in (('ratio-joint',1),('joint-supply',4),('condition-joint',2)):
    assert experiments['coupling'][key]['choice']==count
for name,counts in (("pairs",[77438,1953,177955]),("additional",[45518,928,72043])):
    spend=Counter()
    first=[]
    for pair in experiments[name].values():
        a,b=pair['log']
        assert [a[n]for n in ('seed','advisor','seat','initial')]==[b[n]for n in ('seed','advisor','seat','initial')]
        assert a['first'][5]==b['first'][5] and a['first'][3]!=b['first'][3]
        assert a['first'][-1]==0 and b['first'][-1]==1
        assert (a['commands']==b['commands'])==(a['final']==b['final'])==(pair['difference']is None)
        if pair['difference'] is None:assert a['trajectory']==b['trajectory'] and a['exchange']==b['exchange']
        first.append(pair['difference'][0]if pair['difference']else 0)
        for z in (a,b):
            assert z["nodes"]<=96*z["reviews"] and z["round"]==pair['round']+8
            for axis in ("steps","reviews","nodes"):spend[axis]+=z[axis]
    assert sorted(first)==([0,2,5,7]if name=='pairs' else [1,2])
    assert [spend[k]for k in ("steps","reviews","nodes")]==counts
print("260",dict(metrics),cond["cases"],"all checks passed")
