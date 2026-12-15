"""Reconstruct each timing and choice only on matching numbered draws."""
from collections import Counter,defaultdict
from pathlib import Path
from fractions import Fraction
import json,sys

if not __debug__:
    raise RuntimeError("keep assertions on")
if __name__=="__main__":
    report=Path(sys.argv.pop(1)).resolve()
    sys.path[:0]=[str(Path(__file__).resolve().parent),str(report),str(report.parents[1]/"tools")]

from run171 import get,ts,cut,integer_risk


def fees(z):
    return [int(z.summary[i]) for i in (9,10,11)]


def verify(source,items,weak,strong,trial,ps):
    ids=items
    def canonical(i):
        _,(lead,orders,surge)=ps[i]
        return orders,surge,lead
    def score(i,values):
        return ps[i][0].apply(*integer_risk(values))[1]
    def rank(i,vals):
        return (-score(i,vals),-int(source.candidates[i][10]),canonical(i))
    def best(group,returns,n):
        return min(group,key=lambda i:rank(i,returns[i][:n]))
    def column(z):
        row=defaultdict(list)
        for t in ts(z,4):
            if t[9]=="1":
                assert len(row[int(t[2])])==int(t[3])
                row[int(t[2])].append(int(t[8]))
        return row
    truth=defaultdict(list)
    for z in source,weak,trial:
        for i,v in column(z).items():
            left,right=sorted([v,truth[i]],key=len)
            assert left==right[:len(left)]
            truth[i]=right

    z=trial
    a,b,c=ids
    n=int(source.summary[4])
    survivors={a,b}
    d=int(z.summary[4])
    assert d>0 and z.summary[3]=="staged_shared_panel_ply4" and int(z.summary[5])==3
    p=column(z)
    assert set(p)==set(ids) and all(len(p[i])>=d for i in ids)
    screen=[int(t[2]) for t in ts(z,0)]
    assert sorted(ids,key=canonical)==[i for i in screen if i in ids]
    members=sorted(ids,key=canonical)
    priority=sorted(ids,key=lambda i:rank(i,p[i][:1]))
    phase_cost=Counter()
    paid=Counter()
    completed=Counter()
    cursor=0
    for e in z.events:
        if e[0]=='E':
            ph,i,j,start,stop,cap,old,v,ok=map(int,e[1:])
            assert start==cursor and start<=stop<=cap<=96 and (ok or stop==cap)
            cursor=stop
            phase_cost[ph]+=stop-start
            paid[i]+=stop-start
            completed[i]+=ok
    assert [phase_cost[t] for t in (0,3,4)]==fees(z)
    assert cursor==int(z.summary[2])==sum(fees(z))
    for i,row in enumerate(z.candidates):
        assert paid[i]==int(row[5]) and completed[i]==int(row[6])
        if i in ids:
            assert (int(row[8]),int(row[21]))==(3,d)
            assert int(row[14])==score(i,p[i][:d])
            assert integer_risk(p[i][:d])==tuple(map(int,row[11:13]))
        else:
            assert int(row[8])<3
    seq=[e for e in z.events if e[1]=='4']
    part=iter(z.parts)
    j=0
    incomplete=False
    uppers={}
    transactions=[]
    while seq:
        assert not incomplete and j<64
        group=priority if j==1 else members
        for i in group:
            t=seq.pop(0)
            assert t[:4]==['E','4',str(i),str(j)]
            assert int(t[7])==(3 if not j else 0)
            dr,idx,mid,stage,p1,p3=next(part)
            assert (idx,dr)==(i,j)
            e,l,ok=int(t[4]),int(t[5]),int(t[9])
            transactions.append([j,i,e,mid,l,stage,p1 if stage else None,p3 if stage==3 else None,
                                 int(t[8]) if ok else None])
            if not ok:
                incomplete=True
                if stage:
                    uppers[i]=p3 if stage==3 else p1
                break
        assert seq.pop(0)==["P","4",str(j),"3",str(int(not incomplete))]
        j+=1
    assert j==d+int(incomplete) and next(part,None) is None
    old=int(source.summary[6])
    oriented=int(z.summary[6])
    assert best(ids,p,d)==oriented and best(survivors,truth,n)==old
    assert d<=n
    known={i for i in ids if len(p[i])==d+1}
    for i,hi in uppers.items():
        if len(truth[i])>d:
            assert truth[i][d]<=hi
    # The new draw remains inadmissible for the production rules. Evaluate
    # a distinct hypothetical certificate. Never use the other arm's result.
    proof=None
    if incomplete and known and set(ids)==known|uppers.keys():
        leader=best(known,p,d+1)
        if all(rank(leader,p[leader])<rank(i,p[i]+[u]) for i,u in uppers.items()):
            proof=leader
    m=min(n,min(map(len,truth.values())))
    assert d<=m<=n
    safe_window=d+int(proof is not None)
    assert safe_window<=n or proof is not None
    same_depth=best(ids,truth,n) if m==n else None
    if proof is not None and m>=d+1:
        assert best(ids,truth,d+1)==proof
    old_arm=best(survivors,truth,d)
    lead=source.brief[21]!=z.brief[21]
    rows=[]
    for i in ids:
        obj,_=ps[i]
        y=truth[i]
        rows.append(dict(slot=i,order=members.index(i),w=str(obj.weight),adjustment=obj.adjustment,
                         base=int(z.candidates[i][10]),y=y,
                         upper=score(i,p[i]+[uppers[i]]) if i in uppers else None))
    return dict(short=n-d,old=old,price=oriented,short_control=old_arm,
                common=same_depth,cert=proof,window=safe_window,original=n,paid=fees(z),
                tier2=strong,actual=cursor,cap=cap,prior=fees(source),two=fees(weak),
                draws=d,known=m,control_depth=best(survivors,truth,m),
                matched=best(ids,truth,m),command=lead,same_command_in_pair=source.brief[21]==weak.brief[21],
                opt=source.route[2],reply_changed=source.brief[26:28]!=z.brief[26:28],
                optional=source.route[2] in ids,rows=rows,attempts=transactions)


def report(data):
    m=Counter()
    changed=Counter()
    for a in data:
        old=a["old"]
        added=a["rows"][2]["slot"]
        m["roots"]+=1
        m["optional_present"]+=a["opt"]>=0
        m["optional_final"]+=a["optional"]
        m["third_short"]+=a["price"]==added
        m["ordered_draws_lost"]+=a["short"]
        m["fewer_draws"]+=a["short"]>0
        m["short_changed"]+=a["short_control"]!=old
        m["direct_changed"]+=a["price"]!=old
        m["direct_command"]+=a["command"]
        m["direct_state"]+=a["reply_changed"]
        m["same_depth_surplus"]+=a["common"]==added
        m["matched_full"]+=a["common"] is not None
        m["matched"]+=a["matched"]==added
        m["incomplete"]+=int(any(e[-1] is None for e in a["attempts"]))
        m["proof"]+=a["cert"] is not None
        m["proof_by_depth"]+=a["cert"] is not None and a["window"]==a["original"]
        m["certificate_change"]+=a["cert"] is not None and a["cert"]!=a["price"]
        m["proof_third"]+=a["cert"]==added
        m["less_than_original"]+=a["window"]<a["original"]
        m["larger_than_original"]+=a["window"]>a["original"]
        m["prior_cost"]+=sum(a["prior"])
        m["triple_cost"]+=a["actual"]
        changed[a["original"],a["draws"],a["cert"] is not None]+=1
    print(m)
    print(changed)
    return dict(m)


if __name__=="__main__":
    dest=Path(sys.argv.pop())
    active,plans,chosen,pair,three,reused=get(*map(Path,sys.argv[1:]))
    data=[]
    for k,items in chosen.items():
        z=active[k]
        info=cut(z,plans[k])
        a=verify(z,items,pair[k],info[2][:3],three[k],plans[k])
        a.update(key=z.brief[1][:12],seat=z.meta[10],round=int(z.brief[5]))
        data.append(a)
        if a["common"]==items[2] or a["cert"] is not None:
            print(k,items,a["original"],a["draws"],a["common"],a["price"],a["cert"],a["old"])
    stats=report(data)
    with dest.open("x",encoding="utf8",newline="\n") as f:
        json.dump(dict(counts=stats,inputs=data),f,separators=(",",":"))
        f.write("\n")
