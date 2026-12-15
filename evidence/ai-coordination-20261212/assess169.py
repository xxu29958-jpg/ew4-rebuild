from pathlib import Path
import json
import sys
if __name__=='__main__':
    here = Path(sys.argv.pop(1))
    sys.path[:0] = [str(Path(__file__).resolve().parent),str(here),str(here.parents[1]/"tools")]
from post169 import follow,reduce,command
from run169 import read,setup,run,load,check_arm,integer_risk
from start145 import table


def assess(b,o,r,q,folder,assets=None):
    cuts,trees,base,plans,extra,panel=read(b,o,r,q,folder)
    ref = {k:base[k].brief for k in cuts}
    place = folder/"two"
    source = {r[0]:r for r in table(b/"inputs.txt")}
    if assets and not (place/"96").exists():
        run(place,assets,"96",place/"build/probe.exe",96,0,[source[k] for k in cuts])
    two=load(place,"96",cuts,ref,96,0)
    check_arm(two)
    result=[]
    for k in cuts:
        a,h,g=base[k],extra[k],two[k]
        assert a.pool==h.pool==g.pool and a.route==h.route==g.route
        assert a.summary[1]==h.summary[1]==g.summary[1]
        def prefix(z):
            return [e for e in z.events if e[1]!="4"]
        assert prefix(a)==prefix(h)==prefix(g)
        _,first,pool,_=setup(a,plans[k])
        _,i,expanded,_=setup(h,plans[k])
        _,j,limited,_=setup(g,plans[k])
        assert first==i==j and first not in pool
        assert set(pool)|{first}==set(expanded) and first in limited and len(limited)==2
        def samples(z,i):
            n=int(z.summary[4])
            assert z.summary[3]=="staged_shared_panel_ply4" and z.candidates[i][8]=="3"
            v=[(int(t[3]),int(t[8])) for t in z.events if t[0]=="E" and t[1]=="4" and
               int(t[2])==i and t[9]=="1"][:n]
            assert [d for d,w in v]==list(range(n))
            return [w for d,w in v]
        def score(i,vs):
            obj,plan=plans[k][i]
            return obj.apply(*integer_risk(vs))[1]
        vals={}
        for z,more in [(a,pool),(h,expanded),(g,limited)]:
            for i,value in more.items():
                vs=samples(z,i)
                assert score(i,vs)==value
                left,right=sorted([vs,vals.get(i,[])], key=len)
                assert right[:len(left)]==left
                vals[i]=right
        old,new,m=map(lambda z:int(z.summary[4]),(a,h,g))
        def rank(i,n):
            _,(lead,orders,surge)=plans[k][i]
            assert len(vals[i])>=n
            return -score(i,vals[i][:n]),-int(a.candidates[i][10]),orders,surge,lead
        def choose(ids,n):
            return min(ids,key=lambda i:rank(i,n))
        ai,hi=int(a.summary[6]),int(h.summary[6])
        assert choose(pool,old)==ai and choose(expanded,new)==hi
        n=min(old,m)
        other=choose(pool,new)
        best=choose(expanded,n)
        out=dict(id=a.brief[1][:12],seat=a.meta[10],round=int(a.brief[5]),first=first,
                 old=ai,extra=hi,short=other,matched=best,draws=[old,new,m],
                 cost=[list(map(int,z.brief[15:18])) for z in (a,h,g)],
                 same_command=a.brief[21]==h.brief[21], same_rng=a.brief[23:26]==h.brief[23:26],
                 same_state=a.brief[26:28]==h.brief[26:28],rows=[])
        for i in sorted(expanded):
            obj,_=plans[k][i]
            out['rows'].append(dict(slot=i,base=int(a.candidates[i][10]),w=str(obj.weight),offset=obj.adjustment,
                                    vs=vals[i],short=score(i,vals[i][:new]),final=score(i,vals[i][:n])))
        print(a.meta[10],old,new,m,"ranks",first,ai,other,hi,best,
              "matched",score(first,vals[first][:n]),max(score(i,vals[i][:n]) for i in pool))
        result.append(out)
    return result

def second(z,contracts):
    accepted = [i for i,c in enumerate(z.candidates) if int(c[8])>=2]
    panels=sum(t[0]=='P' and t[1]=='3' and t[-1]=='1' for t in z.events)
    def raw(i):
        return [int(t[8]) for t in z.events if t[0]=='E' and t[1]=='3' and int(t[2])==i][:panels]
    def choose(i):
        obj,(lead,rows,spec)=contracts[i]
        v=obj.apply(*integer_risk(raw(i)))[1]
        return (-v,-int(z.candidates[i][10]),rows,spec,lead)
    return [(i,-choose(i)[0]) for i in sorted(accepted,key=choose)]


def summary(b,o,r,q,folder,earlier,output):
    results = assess(b,o,r,q,folder)
    cuts,trees,base,plans,extra,panel=read(b,o,r,q,folder)
    for k,item in zip(cuts,results,strict=True):
        a=base[k]
        item["s2"]=second(a,plans[k])
        assert item["draws"][0] <= item["draws"][2]
        assert item["draws"][0] == item["draws"][1]+1
        assert item["same_command"] and item["same_rng"]
        def preference(i):
            _,(lead,orders,surge)=plans[k][i]
            return (-int(a.candidates[i][10]),orders,surge,lead)
        ids=[row["slot"] for row in item["rows"]]
        item["ties"]=sorted(ids,key=preference)
    def tree(z):
        return dict(cost=int(z.brief[14]),winner=int(z.summary[6]),
                    calls=sum(t[0]=="V" for t in z.events),draws=int(z.summary[4]),
                    results=[int(c[14]) if c[18] in z.eligible else None for c in z.candidates],
                    returns=[[int(t[8]) for t in z.events if t[:2]==["E","4"] and int(t[2])==i and t[9]=="1"]
                             [:int(z.summary[4])] for i in range(len(z.candidates))])
    probes=[]
    for k in trees:
        a,h,p=base[k],extra[k],panel[k]
        assert a.chosen==h.chosen==p.chosen
        assert a.brief[21:28]==h.brief[21:28]==p.brief[21:28]
        setup(p,plans[k])
        probes.append(dict(id=a.brief[1][:12],seat=a.meta[10],round=int(a.brief[5]),
                           native=tree(a),reversed=tree(h),all=tree(p)))
    post=[]
    for k,rows,state,replies,archived in follow(b,o,r,q,folder,earlier):
        receipt=reduce(rows,state,replies)
        a,h=base[k],extra[k]
        for slab,x,g,z in zip(receipt["branches"],state,replies,(a,h),strict=True):
            assert x["J"][0].digest==z.brief[27]
            f=x["N"][0]
            slab.update(primary=[f.front,f.mission,f.target],actions=[command(t) for t in x["A"]],
                        start=[[s.sector,s.uid,s.tile,s.target,s.progress] for s in x["R"]],
                        end=[[s.sector,s.uid,s.tile,s.target,s.progress] for s in x["Y"]])
        assert [v[1:] for v in state[0]["A"]]==[v[1:] for v in state[1]["A"]]
        for v in ("A","N"):
            assert [u[1:] for u in replies[0][v]]==[u[1:] for u in replies[1][v]]
        assert replies[0]["E"][0].rng==replies[1]["E"][0].rng
        receipt.update(id=a.brief[1][:12],archived=archived)
        print(receipt["nation"],[row["end"] for row in receipt["branches"]])
        post.append(receipt)
    assert len(post)==3
    with output.open("x",encoding="utf8",newline="\n") as f:
        json.dump(dict(staged=results,trees=probes,follow=post), f,ensure_ascii=False,separators=(",",":"))
        f.write("\n")


if __name__=="__main__":
    summary(*map(Path,sys.argv[1:]))
