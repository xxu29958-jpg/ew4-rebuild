"""Reconcile archived country cash changes, local debits, field support and diplomatic aid."""
import json
from pathlib import Path
from collections import Counter
import sys
sys.path.insert(0,str(Path(sys.argv[1] if len(sys.argv)>1 else Path(__file__).resolve().parents[2])/"tools"))
from strategy_lab.commitments import Posting,reconcile as check_book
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
def local(rows):
    result={s:[g,i]for s,g,i in rows}
    assert len(result)==len(rows) and all(min(v)>=0 for v in result.values())
    return result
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
    who,(start,end),acts=bind(j,y)
    z=y["ledger"]
    close,=z["B"]
    assert end[:3]==close[:3] and len(y["end"])==64
    bank=start[:3]
    by=local(y["balances"])
    for t,b in ((start,by),(end,local(z["L"]))):
        assert [sum(v[i]for v in b.values())for i in range(2)]==t[3:5]
        assert min(t[0]-t[3],t[1]-t[4])>=0
    wallets=[[]for _ in range(3)]
    def post(k,kind,amount,event,claim=None):
        if amount:
            line=wallets[k]
            line.append(Posting(len(line),event,(who,k),kind,amount,claim))
    for s,amount in by.items():
        for k,n in enumerate(amount):
            post(k,"hold",n,("opening",s),s)
    for s,priority,g,b,f in z["D"]:
        for k,n in enumerate((g,b,f)):
            post(k,"request",n,("request",s))
    def apply(s,g,i,f,event):
        amount=[g,i,f]
        account=by.setdefault(s,[0,0])
        for k,paid in enumerate(amount):
            if paid>0 and k<2:
                post(k,"settle",paid,event,s)
            elif paid>0:
                post(k,"pay",paid,event)
            elif paid<0:
                post(k,"credit",-paid,event)
                if k<2:
                    post(k,"hold",-paid,("allocate",event),("incoming",event))
            bank[k]-=paid
            if k<2:
                account[k]-=paid
                assert account[k]>=0 and 0<=sum(v[k]for v in by.values())<=bank[k]
    spent=[i for i,t in enumerate(acts)if any(t[-4:-1])]
    assert [i for i,s in z["C"]]==spent
    for i,s in z["C"]:
        a=acts[i]
        assert a[4] and a[0]in(4,13,15)
        assert close[5] or s!=close[4]
        apply(s,*a[-4:-1],("action",i))
        count.update(charged=1,paid=a[-4],production=a[-3],food=-a[-2])
    assert len({u for u,*row in z["W"]})==len(z["W"])
    for uid,s,replaced,distance in z["W"]:
        assert uid>0 and replaced>0 and distance>=0
        used=(replaced+2)//3
        apply(s,0,used,0,("restored",uid))
        count.update(workshops=used,healed=replaced,recipients=1)
    assert len(z["G"])<=1
    for donor,other,g,i,f in z["G"]:
        assert who==other and donor==close[3] and donor!=other and min(g,i)>=0 and f==0 and close[6]>=0
        apply(close[6],-g,-i,0,("aid",donor))
        count.update(gifts=1,aid=g,aidind=i)
    assert bank==end[:3] and by==local(z["L"]),(j,bank,end[:3],[(s,v,local(z["L"]).get(s))for s,v in by.items()if v!=local(z["L"]).get(s)])
    for k,entries in enumerate(wallets):
        account=check_book((who,k),start[k],entries)
        assert account.stock==end[k] and account.held==(end[3+k]if k<2 else 0) and account.in_transit==0
    count.update(receipts=1,accounts=len(by),orders=len(acts),books=len(wallets))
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
