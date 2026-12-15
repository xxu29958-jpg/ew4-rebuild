"""Read prefixes before admitting a third item in two isolated diagnostic arms."""
from pathlib import Path
from collections import Counter,defaultdict
import sys,json

if not __debug__:
    raise RuntimeError("enable checks")
if __name__=="__main__":
    root=Path(sys.argv.pop(1)).resolve()
    sys.path[:0]=[str(root),str(root.parents[1]/"tools")]

from exposure166 import cohort
from repeat170 import check
from against153 import setup, load, check_arm, classify
from strategy_lab.batches import integer_risk
from start145 import run,sha,table

def ts(z,d):
 return [e for e in z.events if e[0]=="E" and int(e[1])==d]
def cut(z,ps):
 def order(i):
  obj,(lead,orders,surge)=ps[i]
  return -int(z.candidates[i][10]),orders,surge,lead
 def score(i,src):
  return ps[i][0].apply(*integer_risk(src))[-1]
 shared,early,pool,_=setup(z,ps)
 if not shared:return
 n2=sum(1 for e in z.events if e[0]=='P' and e[1]=='3' and e[4]=='1')
 d2=ts(z,3)
 vals=defaultdict(list)
 for t in d2:
  if int(t[3])<n2:vals[int(t[2])].append(int(t[8]))
 assert n2 and all(len(v)==n2 for v in vals.values())
 cap=int(d2[0][6])
 remain=cap-int(z.brief[15])-int(z.brief[16])
 ranked=sorted(vals,key=lambda i:(-score(i,vals[i]),order(i)))
 assert ranked[:len(pool)] and set(ranked[:len(pool)])==set(pool)
 return early,ranked,[(i,score(i,vals[i]))for i in ranked],list(pool),n2,remain,cap


def reference(b,o,r,q,pre,folder,prior,named):
    base,changed,record=check(b,o,r,q,pre,folder,prior,named)
    _,plans,index=cohort(b,o,r,q)
    return base|changed,plans,index


def get(b,o,r,q,pre,folder,prior,named,prev,loc,assets=None):
    active,plans,index=reference(b,o,r,q,pre,folder,prior,named)
    selected={}
    for k,z in active.items():
        info=cut(z,plans[k])
        if info is None:
            continue
        early,ranked,s,pool,n,left,cap=info
        if len(pool)!=2 or len(ranked)<3 or s[1][1]-s[2][1]>20:
            continue
        assert n==1 and 27<=left<54
        selected[k]=ranked[:3]
    # Reuse an existing diagnostic if a two-offer set is identical.
    cuts=classify(active,plans)["cut"]
    ref={k:active[k].brief for k in cuts}
    earlier=load(prev/"two","96",cuts,ref,96,0)
    check_arm(earlier)
    pair={k:z for k,z in earlier.items() if k in selected and
          {selected[k][0],selected[k][2]}==set(setup(z,plans[k])[2])}
    reused=set(pair)

    def arm(label,keys):
        place=loc/label
        out=place/"96/detail.tsv.parts"
        ref={k:active[k].brief for k in keys}
        seal=place/"96/parts.sha256"
        if assets and not (place/"96").exists():
            run(place,assets,"96",place/"build/probe.exe",96,0,[[k,ref[k][1],index[k]] for k in keys])
            with seal.open('x') as f:
                f.write(sha(out))
        assert seal.read_text()==sha(out)
        obs=load(place,"96",keys,ref,96,0)
        if label=="pair":
            check_arm(obs)
        records=defaultdict(list)
        for k,*row in table(out):
            records[k].append(tuple(map(int,row)))
        assert set(records)==set(obs)
        for k,z in obs.items():
            z.parts=records[k]
            a=active[k]
            assert a.pool==z.pool and a.route==z.route and a.meta[:11]+a.meta[15:]==z.meta[:11]+z.meta[15:] and a.directives==z.directives
            assert z.summary[1]==a.summary[1] and z.summary[9:11]==a.summary[9:11]
            assert [e for e in z.events if e[1]!='4']==[e for e in a.events if e[1]!='4']
            for trial,(d,i,cursor,stage,y1,y3) in zip(ts(z,4),z.parts,strict=True):
                assert (i,d)==tuple(map(int,trial[2:4]))
                start,end,limit=map(int,trial[4:7])
                assert start<=cursor<=end<=limit and stage in (0,1,3)
                if stage==3:
                    assert y3<=y1
                if trial[9]=='1':
                    assert stage==3 and int(trial[8])<=y3
                else:
                    assert int(trial[9])==0
            if label=="pair":
                assert set(setup(z,plans[k])[2])=={selected[k][0],selected[k][2]}
        return obs

    pair.update(arm("pair",[k for k in selected if k not in reused]))
    three=arm("three",list(selected))
    assert set(pair)==set(three)==set(selected)
    return active,plans,selected,pair,three,reused


if __name__=="__main__":
    active,plans,selected,pair,three,reused=get(*map(Path,sys.argv[1:]))
    print("recorded families",len(selected),len(reused))
    for k in sorted(reused):
        print(k,selected[k],three[k].parts)
        print(ts(three[k],4))
