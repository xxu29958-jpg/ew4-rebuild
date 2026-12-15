"""Construct private probes or compare their charges and movements against issued commands."""
from pathlib import Path
from collections import Counter,defaultdict
import json
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from state147 import read,table,sha


def ready(data,b,kind):
    ref={r[0]:r[4] for r in table(b/"96/trace.tsv")}
    paths={k:(h,p) for k,h,p in table(b/"inputs.txt")}
    orders=[d for g in data.values() for d in g["D"]]
    if kind=="entries":
        rows=[d for d in orders if (d.mission==1 and (d.enter==1 or d.allied)) or
              (d.mission==0 and (d.owner==data[d.key]["I"][0].seat or d.allied))]
        rows+= [d for d in orders if d.mission==1 and d.owner==data[d.key]["I"][0].seat and
                not d.enter and d.holder<0][:8]
    else:
        rows=[d for d in orders if d.mission==1 and d.owner==data[d.key]["I"][0].seat and
              d.holder<0 and d.seen and d.enter>=0]
    for k,t in dict.fromkeys((d.key,d.target)for d in rows):
        h,p=paths[k]
        yield [k,str(t),h,p] if kind=="entries" else [k,str(t),str(int(k=="cycle2step405")),h,ref[k],p]


def summarize(data,b,q):
    path=q/"funds.tsv"
    results={}
    for flag,*f in table(path):
        if flag=="I":
            key,t,*fields=f
            group=results[key,int(t)]=defaultdict(list)
            group["I"]=list(map(int,fields))
        elif flag=="F":
            assert [key,t]==f
            group["done"]=True
        else:
            assert flag in ("C","U","P","E") and not group["done"]
            group[flag].append(tuple(map(int,f)))
    assert list(results)==[(k,int(t))for k,t,*_ in ready(data,b,"funds")]
    accounts=defaultdict(Counter)
    for (k,t),s in results.items():
        assert s["done"]
        g=data[k]
        d,=[d for d in g["D"] if d.mission==1 and d.target==t]
        z,=[z for z in g["Z"] if z.sector==d.sector]
        seat,sector,gold,ind,cash,industry,food=s["I"]
        assert seat==d.owner and sector==d.sector
        assert (cash,industry,food)==g["B"][0][2:5]
        balance,=[l for l in g["L"]if l.sector==sector and l.tick==d.tick]
        assert (gold,ind)==(balance.gold,balance.ind)
        cards=s["C"]
        for _,money,steel,national,can,paid in cards:
            assert can==paid==bool(national and gold>=money and ind>=steel)
        bought=[a for a in g["A"] if a.dst==t and a.command==4 and a.newuid and not a.uid]
        entered=[a for a in g["A"] if a.dst==t and a.command==1]
        assert len(bought)+len(entered)<=1
        assert bool(bought or entered)==(z.holder>=0)
        for a in bought:
            assert (a.card,a.gold,a.ind,1,1,1) in cards
        for name in ("all","with_units"if d.count or d.commandable else "no_units"):
            accounts[name].update(dict(
                targets=1,offers=len(cards),payments=sum(c[-1]for c in cards),
                adjacent=d.enter,within_request=gold>=d.gold and ind>=d.ind,
                national=any(c[3] for c in cards),payable=any(c[4]for c in cards),
                bought=bool(bought),occupied_by_movement=bool(entered),ended_empty=z.holder<0))
    direct=[]
    inputs=[]
    for kind,k,t,*extra in table(q/"entries.tsv"):
        if kind=="G":
            inputs.append((k,int(t)))
        elif kind=="U":
            uid,src,*_=map(int,extra)
            assert (k,int(t))==inputs[-1]
            if int(extra[12])==0:
                direct.append([data[k]["I"][0].nation,data[k]["I"][0].round,int(t),uid,src,
                               any(a.uid==uid and a.command==1 and a.dst==int(t) for a in data[k]["A"])])
    assert inputs==[(k,int(t))for k,t,*_ in ready(data,b,"entries")]
    focus=results["cycle2step405",5509]
    assert sum(u[-1]+1 for u in focus["U"])==len(focus["P"])
    return dict(accounts=accounts,direct=direct,route=focus,charges=sha(path),probes=sha(q/"entries.tsv"))


if __name__=="__main__":
    q,b,probe=map(Path,sys.argv[1:4])
    data,_=read(q,b)
    if sys.argv[4] in ("entries","funds"):
        for row in ready(data,b,sys.argv[4]):
            print(*row,sep="\t")
    else:
        payload=summarize(data,b,probe)
        with Path(sys.argv[4]).open("x",encoding="utf-8",newline="\n")as f:
            json.dump(payload,f,indent=2)
            f.write("\n")
