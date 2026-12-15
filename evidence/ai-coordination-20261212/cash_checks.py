"""Check a before/after 1805 country ledger against the recorded authority and commands."""
from strategy_lab.commitments import Posting,reconcile as check_book

if not __debug__:
    raise RuntimeError("assertions required")

def local(rows):
    result={s:[g,i]for s,g,i in rows}
    assert len(result)==len(rows) and all(min(v)>=0 for v in result.values())
    return result

def verify_cash(j,y,count,who,bounds,acts):
    start,end=bounds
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
