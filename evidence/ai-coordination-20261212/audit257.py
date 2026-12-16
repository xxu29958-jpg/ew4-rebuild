"""Partition historical charged nodes, then vary only already settled columns, never live budgets."""
from collections import Counter, defaultdict
from pathlib import Path
import csv
import hashlib
import json
import sys
import math

if not __debug__:
    raise RuntimeError("assertions required")


def digest(f):
    return hashlib.sha256(f.read_bytes()).hexdigest()


def read(p):
    groups={}
    with p.open(encoding="utf8") as f:
        for line in f:
            k,*fields=line.rstrip("\n").split("\t")
            if k=="I":
                assert fields[0] not in groups
                g=groups[fields[0]]=defaultdict(list)
            if k in ("E","P","V","G"):
                fields=list(map(int,fields))
            g[k].append(fields)
    return groups


def trunc(n,d):
    return (1 if n>=0 else -1)*(abs(n)//d)


def components(values):
    n=len(values)
    assert n
    tail=sum(min(4,n-4*j)*v for j,v in enumerate(sorted(values)) if n>4*j)
    return trunc(sum(values),n),trunc(tail,n)


class Judge:
    def __init__(self,g,log,output):
        t=g["T"][0]
        self.n=int(t[3])
        self.chosen=int(t[5])
        self.candidates={int(o[0]):o for o in g["R"]}
        # Final traversal order is the canonical key order, not string order of a hash.
        self.pool=[i for ph,i,j,*_ in g["E"] if ph==4 and j==0]
        assert len(self.pool)==int(t[4])
        self.returns={i:[e[7] for e in g["E"] if e[0]==4 and e[1]==i and e[2]<self.n]for i in self.pool}
        self.args={}
        self.output=output
        for b in log["B"]:
            if b[0]!="4": continue
            i=int(b[1])
            assert int(b[7])==self.returns[i][int(b[3])]
            assert self.args.setdefault(i,b[8:])==b[8:]
        for i in self.pool:
            a=self.candidates[i]
            values=self.returns[i]
            assert self.n==len(values)==int(a[20])
            assert tuple(map(int,a[10:12]))==components(values)
            assert self.score(i,values)==int(a[13])
        assert self.elect(self.returns)==self.chosen

    def score(self,i,values,omit_credit=False):
        args=self.args[i]
        w=float(args[0])
        a,c=components(values)
        y=a+(c-a)*w if a*c>0 else a*(1-w)+c*w
        point=math.trunc(y+math.copysign(0.5,y))-int(args[1])
        total=point+(0 if omit_credit else min(int(args[2]),int(args[3])))
        if self.output:
            print(*args[:2],0 if omit_credit else args[2],args[3],a,c,total,len(values),*values,file=self.output)
        return total

    def priority(self,i,total):
        return total,int(self.candidates[i][9]),-self.pool.index(i)

    def elect(self,table,omit_credit=False):
        return max(table,key=lambda i:self.priority(i,self.score(i,table[i],omit_credit)))


def audit_bill(z,n):
    t=z["T"][0]
    assert z["I"][0][1:3]==["96","0"]
    cursor=0
    charge=Counter()
    sources={}
    seen=set()
    for row in z["E"]:
        ph,i,j,start,end,cap,depth,value,ok,who,leaves,local=row
        assert start==cursor<=end<=cap<=96
        assert (ph,i,j) not in seen
        seen.add((ph,i,j))
        cost=end-start
        if who>=0:
            assert cost==leaves==local==0 and ok and sources[ph,who,j]==value
            n["read_entire"]+=1
        elif ok:
            sources[ph,i,j]=value
        if ph in (3,4) and depth and who<0:
            n["prefix_"+str(depth)]+=1
        n["read_terminal"]+=leaves
        n["read_local"]+=local
        n["attempts"]+=1
        n["charged"]+=cost
        n["free"]+=not cost
        n["winner" if i==int(t[5]) else "others"]+=cost
        charge[i]+=cost
        cursor=end
    assert cursor==int(t[1])==sum(map(int,t[8:11]))
    assert all(charge[int(v[0])]==int(v[4]) for v in z["R"])
    n["unspent"]+=96-cursor
    n["reviews"]+=1
    n["offers"]+=len(z["R"])
    n["legal"]+=sum(int(v[2]) for v in z["R"])
    assert len(z["G"])==1
    for i,v in enumerate(z["G"][0]):
        n["graph_"+str(i)]+=v
    return t


def panel(g,log,n,f,output):
    t=audit_bill(g,n)
    assert t[2]=="staged_shared_panel_ply4" and not g["V"]
    m=Judge(g,log,output)
    positions={int(a[0]):int(a[7]) for a in g["R"]}
    visits=Counter()
    partial=[]
    cost=Counter()
    for ph,i,j,start,end,_,depth,value,ok,who,leaves,local in g["E"]:
        visits[i]+=ok
        assert ph in (0,3,4)
        cost[ph]+=end-start
        if ph!=4 or j<m.n:
            assert ok
            label="screen" if ph==0 else "contender" if ph==3 else "final"
            if positions[i]!=(1 if ph==0 else 2 if ph==3 else 3):
                assert ph<4
                label+="_promoted"
        else:
            assert j==m.n
            partial.append((i,j,value,ok))
            label="lost_peer" if ok else "unfinished"
            n[label+"_attempts"]+=1
            n["lost_terminal"]+=leaves
            n["lost_local"]+=local
        n[label]+=end-start
    assert [cost[j] for j in (0,3,4)]==list(map(int,t[8:11]))
    assert all(visits[int(a[0])]==int(a[5]) for a in g["R"])
    for a in g["R"]:
        k=int(a[0])
        if not int(a[2]): continue
        n["visits"]+=int(a[5])
        n["support"]+=int(a[20])
        n["stage_"+a[7]]+=1
        if positions[k]<3: assert int(a[20])==1
    assert g["P"][-1][-1]==int(not partial)
    assert sum(1 for p in g["P"]if p[0]==4 and p[-1])==m.n
    n["complete_panels"]+=m.n
    n["attempted_last"]+=bool(partial)
    data=m.returns
    assert m.n>=2
    omit=[m.elect({k:v[:j]+v[j+1:] for k,v in data.items()}) for j in range(m.n)]
    f["deletions"]+=m.n
    f["switch"]+=sum(a!=m.chosen for a in omit)
    f["any"]+=any(a!=m.chosen for a in omit)
    f["first"]+=omit[0]!=m.chosen
    f["last"]+=omit[-1]!=m.chosen
    f["tie"]+=sum(1 for i in m.pool if m.candidates[i][13]==m.candidates[m.chosen][13])>1
    f["diff_information"]+=len({min(map(int,a[2:]))for a in m.args.values()})>1
    f["information"]+=m.elect(data,True)!=m.chosen
    f["receivers"]+=len(data)
    f["complete_rows"]+=sum(len(v)for v in data.values())
    f["constant"]+=sum(len(set(v))==1 for v in data.values())
    # No initial return proof for an unattempted competitor. No numeric sentinel for uncertainty.
    if not partial: return
    assert [v[0] for v in partial]==m.pool[:len(partial)] and not partial[-1][3]
    assert all(v[3] for v in partial[:-1])
    f["partial"]+=1
    if len(partial)<len(m.pool):
        f["no_start"]+=1
        return
    i,j,reported,_=partial[-1]
    assert all(int(a[2])==i for a in log["B"] if a[0]=="4" and int(a[1])==i)
    proof=[q for q in log["C"] if int(q[0])==i and int(q[1])==j]
    if not proof:
        f["no_proof"]+=1
        return
    assert len(proof)==1
    q=proof[0]
    ceiling=min(int(q[2]),int(q[7]))
    assert ceiling==reported
    test={k:data[k]+[v] for k,_,v,_ in partial}
    candidate=m.elect(test)
    f["bounded"]+=1
    if i!=candidate:
        f["certified"]+=1
        f["new"]+=m.chosen!=candidate
    else: f["ambiguous"]+=1


def tree(z,n):
    t=audit_bill(z,n)
    assert t[2]=="ismcts_ucb" and not z["P"]
    bills=[v for v in z["E"]if v[0]==2]
    assert len(bills)==len(z["V"])==int(t[12])
    groups=defaultdict(list)
    n["screen"]+=int(t[8])
    for e,v in zip(bills,z["V"],strict=True):
        assert v[:2]==e[1:3] and e[8] and not v[14]
        assert v[2] in (1,3,4) and e[4]-e[3]==1+sum(v[4:7])
        n["visits"]+=1
        n["depth_"+str(v[2])]+=1
        n["cut"]+=v[3]
        n["empty_charged"]+=not v[7] and bool(v[4])
        for j,label in enumerate(("response","reply","terminal")):
            n[label]+=v[j+4]
            n[label+"_alternatives"]+=v[j+7]
        groups[e[1]].append(e[7])
    for a in z["R"]:
        if not int(a[2]): continue
        vals=groups[int(a[0])]
        assert len(vals)==int(a[5])==int(a[20])
        assert components(vals)==tuple(map(int,a[10:12]))
    constant=all(len(set(v))==1 for v in groups.values())
    single=all(v[2]==1 for v in z["V"])
    n["only_first"]+=single
    n["one_value"]+=constant
    n["both"]+=single and constant
    if single and constant:
        n["later_identical_value"]+=len(bills)-len(groups)


def collect(source,treebase,output):
    result={}
    proofs={}
    seen=set()
    for tag in ("initial","next"):
        p=source/(tag+".events")
        b=source/(tag+".tsv.stderr")
        proofs[p.name]=digest(p)
        proofs[b.name]=digest(b)
        extra=read(b)
        data=read(p)
        assert data.keys()==extra.keys()
        n=Counter()
        f=Counter()
        for key,g in data.items():
            panel(g,extra[key],n,f,output)
            seen.add(g["T"][0][0])
        result[tag]=dict(cost=n,sensitivity=f)
    result["panel_views"]=len(seen)
    narrow=treebase/"base.events"
    proofs[narrow.name]=digest(narrow)
    n=Counter()
    keys=set()
    for z in read(narrow).values():
        if z["V"]:
            tree(z,n)
            keys.add(z["T"][0][0])
    result.update(tree=n,tree_views=len(keys),sources=proofs)
    return result


if __name__=="__main__":
    folder=Path(sys.argv[1])
    if len(sys.argv)==3:
        with Path(sys.argv[2]).open("x",encoding="utf8",newline="\n") as out:
            result=collect(folder/"signals244",folder/"frontier241",out)
    else:
        result=collect(folder/"signals244",folder/"frontier241",None)
    print(json.dumps(result,sort_keys=True,indent=1))
