"""Verify the bound and the private paired campaigns, without simulating."""
import json
import sys
from pathlib import Path
from collections import Counter
sys.path.insert(0,str(Path(__file__).resolve().parent))
import audit253 as mod

if not __debug__:
    raise RuntimeError("Enable checks")
x=Path(sys.argv[1]).resolve()
previous=x.parent/"refresh253"
D=x/"pairs"
sha=mod.sha

base=mod.load_run(previous/'opening3.tsv')
cs=json.loads((previous/'cases.json').read_text('utf8'))
interested=[k for k,v in base.items() if v['Q'][13]or v['Q'][15]or any(s.count(' | ')>1 for s in v['D'].values())]



import struct
from fractions import Fraction as Q

def number(v):
 return Q(struct.unpack('!f',v.to_bytes(4,'big'))[0])

def view254(file):
 groups=[];hits={};plain=[]
 for row in file.read_text(encoding='utf8').splitlines(True):
  if row.startswith("B "):key=row.split()[1]
  elif row.startswith("L "):hits[key]=list(map(int,row.split()[1:2+1]));continue
  elif row.startswith("G "):
   ia,open_,score,hold,tile,place,n,*words=map(int,row.split()[1:])
   assert len(words)==4*n and n>=2
   val=struct.unpack('!d',score.to_bytes(8,'big'))[0]
   claims=[(s,k,face,number(p)) for s,k,face,p in zip(*[iter(words)]*4)]
   assert all(0<=p<=1 for s,k,c,p in claims)
   faces=set(t[2]for t in claims)
   total=sum(p*c for s,k,c,p in claims)
   c=max(faces)
   upper=Q()
   left=Q(1)
   for _,_,v,p in sorted(claims,key=lambda b:-b[2]):
    take=min(left,p)
    upper+=take*v;left-=take
   groups.append(dict(key=key,index=ia,open=bool(open_),sector_count=len({t[0]for t in claims}),n=n,claims=claims,
       base=val,hold=bool(hold),tile=tile,city=bool(place),faces=len(faces),
       overflow=max(Q(),total-c),excess=total-upper,total=total,ceiling=c))
   continue
  plain.append(row)
 return groups,hits,plain


groups,hits,plain=view254(x/'scan.tsv')
ex=[q for q in groups if q['city'] and q['overflow']]
changed=mod.load_run(x/'trial.tsv')
varies=[k for k in changed if mod.controls(changed[k])!=mod.controls(base[k])]
switched=[k for k in changed if mod.choice(changed[k])!=mod.choice(base[k])]

import statistics
def primitive(file):
 bins={}
 for line in file.read_text().splitlines():
  items=line.split()
  if items[0]=='sizes':sizes=list(map(int,items[1:]))
  else:
   d,i,count,ns=map(int,items[1:5])
   slots=bins.setdefault(str(d),[[],[]])
   slots[i%4 in (1,2)].append(ns/count)
 assert all(len(b)==6 for v in bins.values() for b in v)
 return dict(bytes=sizes,ns={k:[round(statistics.median(t),2)for t in v]for k,v in bins.items()})
def price(file):
 bins={}
 for line in file.read_text().splitlines():
  items=line.split()
  if items[0]=='size':sizes=list(map(int,items[1:]))
  else:
   d,t,old,count,ns=map(int,items[:5])
   slots=bins.setdefault(str(d)+'_'+str(t),[[],[]])
   slots[1-old].append(ns/count)
 assert all(len(b)==8 for v in bins.values()for b in v)
 return dict(bytes=sizes,ns={k:[round(statistics.median(t),2)for t in v]for k,v in bins.items()})


def tuple_int(row, fields):
    return [int(row[s]) for s in fields.split()]


def census(folder,rows,orders,seat):
    home=[t for t in rows if t["seat"]==seat]
    pressures=[t for t in mod.table(folder,"theater-metrics") if t["seat"]==seat]
    assert [int(t["round"]) for t in home]==list(range(36,45))
    assert [t["round"] for t in pressures]==[t["round"] for t in home]
    dual=Counter()
    for t in mod.table(folder,"exchanges"):
        if t["applied"]=="1" and seat in (t["seat"],t["defender"]):
            ours=t["seat"]==seat
            recv,give=tuple_int(t,"actor_loss victim_loss")
            them=t["defender"] if ours else t["seat"]
            if not ours:
                recv,give=give,recv
            dual["active" if ours else "passive"]+=1
            dual["lost"]+=recv
            dual["dealt"]+=give
            if them in {"0","2","4"}:
                dual["lost_vs_"+them]+=recv
                dual["dealt_vs_"+them]+=give
    return dict(name=home[0]["country"],force=[tuple_int(t,"cities ports units strength") for t in home],
                cash=[tuple_int(t,"gold industry food") for t in home],
                combat=dict(dual),transfers=[tuple_int(t,"assigned_reserves cross_theater_reserves isolated_units")
                                            for t in pressures],orders=sum(t["seat"]==seat for t in orders),
                flow=[sum(int(t[key]) for t in home[1:]) for key in ("units_created","units_removed")])


def prefix(seen,decision,offset=0):
    recorded=[(t[0]+offset,*t[1:7]) for t in decision["C"]]
    actual=[t for t in seen if t[0]>offset]
    assert actual[:len(recorded)]==recorded
    return len(recorded)


def readback(tag,decision,step,peer,steps,commands):
    path=x/"readback"/(tag+".tsv")
    info=mod.bill(path)
    site={}
    names=Counter()
    nodes=0
    reviews={}
    arrivals=0
    checks={}
    for raw in path.read_text().splitlines():
        row=raw.split()
        names[row[0]]+=1
        if row[0]=="R":
            ident,rr,actor,obs,n,k,win=map(int,row[1:])
            assert 0<=n<=96
            nodes+=n
            reviews[ident]=[rr,actor,obs,n,k,win]
        if row[0]=="L":
            at,r,tile,holder,kind,*allies=map(int,row[1:])
            site.setdefault(str(tile),[]).append([at,r,holder,kind,int(2 in allies),int(4 in allies)])
        if row[0]=="C" and row[4]=="1":
            arrivals+=1
        if row[0]=="Replayed":
            assert int(row[1])==steps and raw.endswith("complete state and battle, platform and strategy random states match")
    assert names["Replayed"]==1 and arrivals==commands
    assert reviews[1]==decision["R"] and (not step or reviews[step]==peer["R"])
    for tile,history in site.items():
        assert [v[1] for i,v in enumerate(history) if not i or history[i-1][1]!=v[1]]==list(range(36,45))
        checks[tile]=[history[0]]+[v for i,v in enumerate(history) if i and history[i-1][2]!=v[2]]
    return dict(info=info,nodes=nodes,counts=dict(names),changes=checks,
                focal=[next(v for v in site["5515"] if v[1]==i) for i in range(36,45)])


def compare(a,b):
    i=mod.prefix(a["C"],b["C"])
    focal=list(dict.fromkeys((a["R"][-1],b["R"][-1])))
    return dict(first=[i,a["C"][i:i+1],b["C"][i:i+1]],commands=[len(t["C"]) for t in (a,b)],
                nodes=[t["R"][3] for t in (a,b)],choices=[t["R"][-1] for t in (a,b)],
                scores=[[list(map(int,t["A"][k].split()[:10])) for k in focal] for t in (a,b)],
                changes=mod.order_diff(mod.choice(a),mod.choice(b)),result=mod.ballot(a,b))


def check_games():
    ctrl=[mod.load_run(x/f"controls{i}.tsv") for i in range(2)]
    peers=[mod.load_run(x/f"peers{i}.tsv") for i in range(2)]
    cases={}
    orders={}
    comparisons={}
    for j,k in enumerate(switched):
        assert (int(base[k]["B"][0]),int(base[k]["B"][1]))==(36,2+j*2)
        assert all(ctrl[i][k][v]==ref[k][v] for v in "BRAD" for i,ref in enumerate([base,changed]))
        cases[k]=compare(ctrl[0][k],ctrl[1][k])
        pair=[]
        for i in range(2+2*int(j==0)):
            tag=k+"-"+str(i)
            directory=D/tag
            info=mod.bill(D/(tag+".log"))
            log=(D/(tag+".log")).read_text().splitlines()
            final=json.loads(log[-1])
            assert final["round"]==44 and final["player_won"] is None
            assert int((directory/"steps.txt").read_text())==final["steps"]
            assert sha(directory/"initial.ew4save")==cs[k]["sha"]
            experiment=mod.table(directory,"experiment")[0]
            assert experiment["seat"]=="0" and experiment["advisor_seed"]==experiment["seed"]=="1640995016"
            assert experiment["player_policy"]==experiment["enemy_policy"]=="enhanced"
            assert experiment["domination"]==experiment["steady"]=="1" and experiment["tuning"]=="standard"
            turns=mod.table(directory,"rounds")
            assert {t["focal_seat"] for t in turns}=={"0"}
            moves=mod.table(directory,"commands")
            raw=[tuple(tuple_int(t,"step round seat")+[t["kind"]]+tuple_int(t,"source target card")) for t in moves]
            orders[i]=[(v[0],v[1],v[2],int(v[3]) if v[3].isdecimal() else v[3],*v[4:]) for v in raw]
            decision=ctrl[i%2][k]
            prefix(orders[i],decision)
            step=0
            joint=None
            if i>1:
                assert log[0].startswith("H ") and log[0].split()[2]=="4"
                step=int(log[0].split()[1])
                previous=orders[i-2]
                assert [v for v in previous if v[0]<=step]==[v for v in orders[i] if v[0]<=step]
                key="p"+str(i)
                joint=peers[1][key]
                prefix(previous,peers[0][key],step-1)
                prefix(orders[i],joint,step-1)
                match=compare(peers[0][key],joint)
                match.update(step=step,identical=sha(directory/"final.ew4save")==pair[i-2]["end"],
                             prefix=mod.prefix(previous,orders[i]))
                comparisons[str(i)]=match
            read=None
            if i<3:
                peer_step=197 if not j and i in (0,2) else 0
                target=peers[int(i==2)]["p2"] if peer_step else None
                read=readback(tag,decision,peer_step,target,final["steps"],len(moves))
            else:
                assert comparisons[str(i)]["identical"]
                for f in ("commands","rounds","exchanges","cities","theater-metrics"):
                    assert sha(directory/(f+".tsv"))==sha(D/(k+"-1")/(f+".tsv"))
            pair.append(dict(info=info,steps=final["steps"],end=sha(directory/"final.ew4save"),
                             commands=len(moves),playback=read,
                             actors={s:census(directory,turns,moves,s) for s in ["0","2","4"]}))
        cases[k].update(arms=pair)
    return dict(cases=list(cases.values()),interactions=comparisons)


def check_inputs():
    assert list(hits)==interested==list(changed)
    reference=mod.load_run(x/"clean")
    assert plain==(x/"clean").read_text().splitlines(True)
    assert all(mod.controls(reference[k])==mod.controls(base[k]) for k in interested)
    assert {t["key"] for t in ex}==set(varies)
    sites={(t[0],int(t[1])):list(map(int,t[2:])) for t in map(str.split,(x/"sites.tsv").read_text().splitlines())}
    for row in groups:
        k=row["key"]
        rr,seat,owner,tp,hostile=sites[k,row["tile"]]
        assert row["index"]<=hits[k][0] and [rr,seat]==base[k]["R"][:2]
        assert not row["hold"] and row["city"]==(tp not in (-1,4))
        if row["city"]:
            assert hostile and row["faces"]==1 and row["excess"]==row["overflow"]
    for k in interested:
        assert sha(Path(cs[k]["path"]))==cs[k]["sha"]
    isolated=json.loads((x/"isolated.json").read_text())
    assert len({d["key"] for d in isolated})==len(isolated)
    keys={d["key"] for d in isolated if d["key"]==d["first"]}
    assert not {d["sha"] for d in isolated}&{d["sha"] for d in cs.values()}
    for d in isolated:
        assert sha(Path(d["path"]))==d["sha"]
    ready=[t.split() for t in (x/"eligible.tsv").read_text().splitlines()]
    assert all(v[1]=="28" and v[4:9]==["1","0","0","0","0"] for v in ready)
    assert (x/"original.tsv").read_bytes()==(x/"corrected.tsv").read_bytes()
    unseen=mod.load_run(x/"original.tsv")
    assert keys==unseen.keys()=={v[0] for v in ready}
    city=[v for v in groups if v["city"]]
    return dict(total=len(base),controls=len(reference),pairs=mod.summarize(base,changed,interested),
                spent=[mod.project({k:seq[k] for k in interested}) for seq in (base,changed)],
                calls=sum(t[0] for t in hits.values()),claims=sum(t[1] for t in hits.values()),
                repeated=len(groups),direct=len({(q["key"],q["index"])for q in groups}),
                affected=len({q["key"] for q in groups}),sites=len(city),exposed=len({q["key"] for q in city}),
                extra=len(ex),changed=len(varies),opened=sum(t["open"] for t in ex),
                classification=dict(Counter(sites[t["key"],t["tile"]][-2] for t in ex)),
                sectors=dict(Counter(t["sector_count"]for t in ex)),peak=max(float(t["overflow"]) for t in ex),
                other=sum(int(not t["city"] and t["excess"]>0) for t in groups),
                held=dict(seeds=len({d["seed"]for d in isolated}),raw=len(isolated),unique=len(keys),
                          equal=sha(x/"original.tsv"),project=mod.project(unseen)))


def main():
    bills={name:mod.bill(x/name) for name in
           ("scan.tsv","trial.tsv","sites.tsv","controls0.tsv","controls1.tsv","peers0.tsv","peers1.tsv",
            "eligible.tsv","original.tsv","corrected.tsv","proof.log","primitive.log","price.log")}
    data=dict(receipts=bills,inputs=check_inputs(),pricing=price(x/"price.log"),primitive=primitive(x/"primitive.log"),
              checks=json.loads((x/"proof.log").read_text()),games=check_games())
    print(json.dumps(data,indent=1,sort_keys=True))


if __name__=="__main__":
    main()
