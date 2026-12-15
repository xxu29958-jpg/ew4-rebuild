"""Reconcile archived country cash changes, local debits, field support and diplomatic aid."""
import json
from pathlib import Path
from collections import Counter
import sys
sys.path.insert(0,str(Path(sys.argv[1] if len(sys.argv)>1 else Path(__file__).resolve().parents[2])/"tools"))
sys.path.insert(0,str(Path(__file__).resolve().parent))
from cash_checks import local,verify_cash
from copy import deepcopy
if not __debug__:
    raise RuntimeError("assertions required")
def read(name):
    return json.loads(Path(__file__).with_name(name+".json").read_bytes())
history=read("admission185")
arms=read("handoffs187")['paths']
facts=read("cash188")
assert len(facts)==len(arms)+2*len(history['observations'])==37
assert len({q["end"] for q in facts})==len(facts)
counts=Counter()
def bind(j,y):
    record=y['ledger']
    closing,=record["B"]
    if j<14:
        assert y['group']==185 and y['index']==j//2
        i,r=history['observations'][j//2]
        assert y["source"]==history["rows"][i][0]
        assert y["balances"]+record["L"]==r["limits"]
        assert record["D"]==[[s,p,g,b,0]for s,m,t,c,p,g,b in r["directives"][j%2]]
        return r["seat"],r["allocations"],r["actions"]
    assert y["group"]==187 and y["index"]==j-14
    r=arms[j-14]
    assert r["source"]==y["source"]and r["settled"][2]==y["end"]
    assert record["D"]==[[d[0],*d[5:9]]for d in r["directives"]]
    assert y["balances"]+record["L"]==[t[1:]for t in r['balances']]
    return r['actor'][2],r['cash'],r['action']

def reconcile(j,y,count):
    verify_cash(j,y,count,*bind(j,y))
for j,y in enumerate(facts):
    reconcile(j,y,counts)
assert counts==dict(paid=6570,food=850,orders=658,production=530,healed=414,accounts=209,
                    workshops=138,charged=110,aid=102,recipients=71,receipts=37,aidind=18,gifts=3,books=111)
def gap(case):
    balances=local(case["balances"])
    return any(any(n>m for n,m in zip((g,i),balances.get(s,[0,0]),strict=True))
               for s,p,g,i,f in case['ledger']['D'])
assert sum(map(gap,facts))==34
assert all(x['ledger']['G']==[[2,1,34,6,0]]for x in facts[34:37])
print(counts)
# Keep the national amount but shift one expense to the wrong local account.
def reject(index,corrupt):
    changed=deepcopy(facts[index])
    corrupt(changed["ledger"])
    try:
        reconcile(index,changed,Counter())
    except (AssertionError,ValueError):
        return
    raise AssertionError("false posting accepted")
reject(14,lambda v:v["C"][0].__setitem__(1,1))
reject(14,lambda v:v["W"].pop())
reject(14,lambda v:v["W"].append(v["W"][0]))
reject(34,lambda v:v["G"][0].__setitem__(1,0))
reject(34,lambda v:v["G"].clear())
reject(34,lambda v:v["G"].extend(v["G"]))
reject(10,lambda v:v["D"][0].__setitem__(2,0))
print("rejected",7)
