"""Exact finite checks on conditional membership. All comparisons are on one materialized table.

A row can stand for a joint participation world. Evaluating an extra linear
predicate on an existing row is accounted separately from any simulated move.
The committed holdout stays local. Without arguments run independent public controls.
"""
from collections import Counter, defaultdict
from fractions import Fraction as F
from itertools import product, combinations
from pathlib import Path
from random import Random
import json
import sys

if not __debug__:raise RuntimeError("enable assertions")
sys.path.insert(0,str(Path(__file__).resolve().parent))
from rebuild260 import cases


def observed(table, field):
    # (mass, label, {action: realized utility}). Sharing a label means the
    # actor cannot distinguish the rows, even if legality would disambiguate.
    parts=defaultdict(list)
    for i,(mass,label,actions) in enumerate(table):
        key=(None,label,i)[field]
        parts[key].append((mass,actions))
    best=0
    for rows in parts.values():
        acts=set.intersection(*(set(a) for p,a in rows))
        if not acts:return None
        best+=max(sum(p*a[k]for p,a in rows)for k in acts)
    return F(best,sum(p for p,_,_ in table))


def brute_policy(table):
    # Independent enumerator of all 3^k maps. Does not take an actionwise
    # maximum within a hidden row. A missing continuation invalidates a map.
    best=None
    for mapping in product(range(3),repeat=1+max(obs for p,obs,u in table)):
        total=0
        for p,obs,u in table:
            k=mapping[obs]
            if k not in u:break
            total+=p*u[k]
        else:
            best=max(best,total) if best is not None else total
    return None if best is None else F(best,sum(p for p,_,_ in table))


def probes(n,b,values):
    for select in combinations(range(n),b):
        bits=sum(1<<k for k in select)
        labels=defaultdict(set)
        for world,sign in enumerate(values):
            labels[world&bits].add(sign)
        if min(map(len,labels.values()))==1:return True
    return False


def bounded(stock,lo,hi,allow,loss):
    def subtotal(vals,side):return sum(v for v,k in zip(vals,allow)if k==side)
    yes=subtotal(stock,1)
    if not sum(lo)<=loss<=sum(hi):return set()
    left=max(yes-subtotal(hi,1),yes-loss+subtotal(lo,0))
    right=min(yes-subtotal(lo,1),yes-loss+subtotal(hi,0))
    return set(range(left,right+1))


def losses(rng,c,n):
    stock=[rng.randrange(1,7)for _ in range(n)]
    yes=[rng.randrange(2)for _ in stock]
    lows=[rng.randint(0,h) for h in stock]
    highs=[rng.randint(a,min(a+2,h))for a,h in zip(lows,stock)]
    loss=rng.randint(sum(lows)-1,sum(highs)+1)
    # Exact reachable pairs, not additional branch evaluations.
    e=sum(x*y for x,y in zip(stock,yes))
    def pairs(options):
        result={(0,e)}
        for choices,flag in zip(options,yes):
            result={(used+v,res-v*flag)for used,res in result for v in choices}
        return result
    ps=pairs([range(a,b+1)for a,b in zip(lows,highs)])
    truth={v for l,v in ps if l==loss}
    assert bounded(stock,lows,highs,yes,loss)==truth
    c["bounded_empty"]+=not truth
    c["bounded_reachable_pairs"]+=len(ps)
    # The relaxed interval is exact for divisible integer stock, but not
    # for a forced whole-person exit. The two interpretations are separate.
    loss=rng.randrange(sum(stock)+1)
    whole={v for l,v in pairs([(0,h)for h in stock]) if l==loss}
    relaxed=bounded(stock,[0]*n,stock,yes,loss)
    assert whole<=relaxed==set(range(max(0,e-loss),min(e,sum(stock)-loss)+1))
    c["whole_infeasible"]+=not whole
    c["whole_loose"]+=bool(whole and whole!=relaxed)
    c["whole_holes"]+=bool(whole and len(whole)!=max(whole)-min(whole)+1)


def conditional(rng,c):
    n=rng.randint(1,6)
    k=rng.choice([10,100,1000])
    q=rng.randint(0,k)
    H=rng.randint(1,7)
    M=H+rng.randint(0,10)
    N=rng.randint(1,H)
    S=rng.randint(0,N)
    items=[(h,h+rng.randint(0,8),rng.randrange(2)) for h in rng.choices(range(1,9),k=n)]
    w=[k*h-q*m for h,m,z in items]
    off=k*H-q*M
    fees=rng.randint(0,3)
    shared=rng.randrange(1,4)
    require=rng.randrange(3)==0
    joint=[]
    ratios=[]
    flags=[]
    signs=[]
    total_h=total_m=weighted=0
    for mask in range(1<<n):
        inside=[i for i in range(n) if mask&(1<<i)]
        h=H+sum(items[i][0]for i in inside)
        m=M+sum(items[i][1]for i in inside)
        z=S+sum(items[i][2]for i in inside)
        ratios.append(F(h,m))
        flags.append(F(z,N+len(inside)))
        ok=k*h//m>=q
        assert ok==(off+sum(w[i] for i in inside)>=0)
        signs.append(ok)
        # One common resource, alternative uses with different deadlines.
        # Information is a coarsening of the joint state. The payoff for
        # the current decision is included once.
        label=len(inside)%shared
        p=rng.randint(1,7)
        total_h+=p*h
        total_m+=p*m
        weighted+=p*ratios[-1]
        actions={} if require else {0:-fees}
        if h>=H+1:actions[1]=(9 if ok else -6)-fees
        if z<=S+1:actions[2]=min(12,2+z+len(inside))-fees
        joint.append((p,label,actions))
    c["cases"]+=1
    c["worlds"]+=len(joint)
    c["peak_worlds"]=max(c["peak_worlds"],len(joint))
    assert len(joint)<=64
    c["mean_mismatch"]+=F(total_h,total_m)!=weighted/sum(x[0]for x in joint)
    mark=sum(z for h,m,z in items)
    assert (min(flags),max(flags))==(F(S,N+n-mark),F(S+mark,N+mark))
    extremes=[]
    for reverse,op in [(False,min),(True,max)]:
        h,m=H,M
        values=[F(H,M)]
        for a,b,z in sorted(items,key=lambda t:F(t[0],t[1]),reverse=reverse):
            h+=a
            m+=b
            values.append(F(h,m))
        assert op(values)==op(ratios)
        extremes.append(op(values))
    H1=sum(a for a,b,z in items)
    debt=sum(b-a for a,b,z in items)
    assert min(F(H,M),F(H+1,M+1+debt))<=extremes[0]<=extremes[1]<=F(H+H1,M+H1)
    c["sign_unknown"]+=min(signs)!=max(signs)
    c["quantized_constant"]+=int(k*min(ratios))==int(k*max(ratios))
    c["quantized_ties"]+=sum(int(k*v)==q for v in ratios)
    lo=off+sum(min(a,0) for a in w)
    hi=off+sum(max(a,0) for a in w)
    suffix=sorted(map(abs,w),reverse=True)
    for b in range(n+1):
        width=sum(suffix[:b])
        possible=lo+width>=0 or hi-width<0
        assert probes(n,b,signs)==possible
        c["probe_checks"]+=1
        # At most b independent positive effects from a dedicated source.
        can_reach=off+sum(sorted((a for a in w if a>0),reverse=True)[:b])>=0
        assert can_reach==any(v and i.bit_count()<=b for i,v in enumerate(signs))
        c["subset_checks"]+=1
    fixed,partial,oracle=(observed(joint,i) for i in range(3))
    assert partial==brute_policy(joint)
    assert oracle is not None
    c["partial_infeasible"]+=partial is None
    c["fixed_infeasible"]+=fixed is None
    if fixed is not None:
        assert partial is not None and fixed<=partial
        c["information_improves"]+=fixed<partial
    if partial is not None:
        assert partial<=oracle
        safe=rng.randrange(0,9)
        c["oracle_gap"]+=partial<oracle
        c["oracle_reverses"]+=partial<=safe<oracle
        c["tie_keep_safe"]+=partial==safe
    copies=[(p,o,a | ({10:a[1]}if 1 in a else {}))for p,o,a in joint]
    assert observed(copies,1)==partial
    losses(rng,c,n)


def extras():
    # A common first move under clairvoyance does not certify that move
    # under a common information set. Reveal, copying and missing actions.
    table=[(1,0,{0:10,1:0}),(1,0,{0:0,1:10})]
    assert observed(table,1)==5<8<observed(table,2)==10
    assert observed([(1,0,{0:3}),(1,0,{1:4})],1) is None
    # The orthogonal support result fails under a common shock. Testing a
    # larger weight first can have strictly worse expected stopping time.
    full=[mask.bit_count()>=2 for mask in range(16)]
    assert not probes(4,1,full)
    correlated={0:full[0],15:full[-1]}
    labels=defaultdict(set)
    for state,decision in correlated.items():labels[state&1].add(decision)
    assert len(set(correlated.values()))==2 and max(map(len,labels.values()))==1
    def expected_queries(first):
        expectation=0
        for a,b in product([0,1],repeat=2):
            mass=F((1 if a else 99)*(99 if b else 1),10000)
            known=[2*a,b][first]
            second=[1,2][first]
            expectation+=mass*(1+int(known<1<=known+second))
        return expectation
    assert expected_queries(0)==F(199,100)>F(101,100)==expected_queries(1)
    # Pure guarantees can be improved by randomization if authorized.
    def adversary(p):return min(p,1-p)
    assert max(adversary(0),adversary(1))<adversary(F(1,2))
    def counted(dist):return sum(v//4 for v in dist)
    assert counted([3,3])<counted([6])==counted([2,4])
    def value(a,b):return int(a>0)+10*int(b>=2)
    assert value(1,0)>value(0,1)
    assert max(value(1,1),value(2,0))<max(value(i,2-i)for i in range(3))
    # Joint resource. Per-project values cannot simply be added.
    assert sum([10,10])>max(10*(x+y)for x,y in product([0,1],repeat=2)if x+y<=1)
    assert F(1,2)*(1+F(2,11))==F(13,22)!=F(3,12)


def run(seeds):
    extras()
    c=Counter()
    for seed in seeds:
        conditional(Random(seed),c)
    return c


if __name__=="__main__":
    print(json.dumps(run(cases(Path(sys.argv[1]))["conditional"]if len(sys.argv)>1 else range(128)),sort_keys=True))
