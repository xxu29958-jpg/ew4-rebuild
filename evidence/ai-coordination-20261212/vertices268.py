"""Independent finite checks on thresholds, shared completions and rounding.

No mixed integer solver. Enumerate extreme tail allocations directly.
"""
from collections import Counter
from fractions import Fraction as Q
from itertools import product
from pathlib import Path
import hashlib,json,sys
if not __debug__:raise RuntimeError("assertions required")
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from check268 import group,exact_case,delivery,evaluate,direct
from strategy_lab.reports import assess


def support(w):
    # Every extreme allocation has at most one nonsaturated component.
    # Aggregate repeated representations of an exact-capacity boundary.
    W=sum(w)
    seen=set()
    for bits in range(1<<len(w)):
        item=tuple(4*p*(bits>>i&1)for i,p in enumerate(w))
        gap=W-sum(item)
        if gap<0:continue
        for i,h in enumerate(w):
            if not item[i] and gap<=4*h:
                seen.add(item[:i]+(gap,)+item[i+1:])
    return sorted(seen)


def positive(e,rhs,lhs,hull):
    # Expand the capacity allocation by WORLD instead of aggregating it
    # by receipt like the dynamic program. Recover a single common point.
    W=sum(e.weights)
    active=set(rhs)|set(lhs)
    knots=sorted({t for i in active for t in e.bounds[i]})
    result=None
    def solve(k,r):
        point=[]
        ans=k*W
        for i,(l,h)in enumerate(e.bounds):
            if i not in active:point.append(l);continue
            m=sum(p for p,id in zip(e.weights,lhs)if id==i)
            charge=sum(p+extra for p,extra,id in zip(e.weights,r,rhs)if id==i)
            best,x=max(((m-charge)*x-4*m*max(0,k-x),x)for x in {l,h,max(l,min(k,h))})
            ans+=best
            point.append(x)
        return ans,point
    for row in hull:
        for k in knots:
            z,p=solve(k,row)
            if result is None or z>result:
                result=z
                witness=p
    old,new=evaluate(e,[rhs],[lhs],witness)
    assert Q(result,2*W)==new[0][0]-old[0][0]
    return Q(result,2*W),len(hull)*len(knots)


def simple(e,old,new):
    """Corner interpolation of envelope and one signed mean / tail transport bound."""
    values=dict()
    for s,t in product(old,new):
        a=Counter()
        b=Counter()
        for i,j,k in zip(e.weights,s,t):
            a[j]+=i
            b[k]+=i
        def one(m,n):
            # Upper bound score(m)-score(n).
            ex=sum((m[j]-n[j])*e.bounds[j][int(m[j]>n[j])]for j in set(m)|set(n))
            excess=n-m
            if excess:
                delta=min(sum(e.weights),4*sum(excess.values()))
                ex+=delta*max(0,max(e.bounds[j][1]for j in m)-min(e.bounds[j][0]for j in excess))
            return Q(ex,2*sum(e.weights))
        values[s,t]=(-one(a,b),one(b,a))
    lower=min(max(values[s,t][0]for t in new)for s in old)
    upper=max(min(values[s,t][1]for s in old)for t in new)
    return lower,upper


def probes():
    def u(v):return direct(v,(1,)*len(v))[0]
    assert [u((x,5,5,5))-u((x,x,x,0))for x in (0,5,10)]==[Q(15,8),Q(25,8),Q(15,8)]
    def gap(x):
        m=max(u((x,1,1,2)),u((x,)*4))
        return max(m,u((x,x,x,10)))-m
    assert gap(1)==gap(2)==1 and gap(Q(8,7))==Q(31,28)
    flat=u((10,10,100,100))
    chase=u((0,48,102,102))
    committed=u((10,10,102,102))
    assert (flat,chase,committed)==(Q(65,2),Q(63,2),33)
    assert u((0,48))==12>u((10,10))
    assert direct((0,3),(1,1))[1]==1 and direct((-1,2),(1,1))[1]==-1
    assert direct((0,2),(1,5))==(Q(7,6),1)
    v=[u((x,2))-u((x,0)) for x in range(11)]
    assert (min(v),max(v))==(Q(1,2),Q(3,2))
    return 6


def suite(seeds,sizes):
    totals=Counter(probes=probes())
    dig=hashlib.sha256()
    for name,size in sizes.items():
        for i in range(size):
            rnd=group(seeds[name],name,i)
            e,a,b,meta=(exact_case if name=='small'else delivery)(rnd)
            s,t=a[rnd.randrange(len(a))],b[rnd.randrange(len(b))]
            hull=support(e.weights)
            upper,c=positive(e,s,t,hull)
            neg,d=positive(e,t,s,hull)
            tally=assess(e,[s],[t],complete=(True,True),cells=180000)
            assert tally.sharp and (tally.lower,tally.upper)==(-neg,upper)
            # Validate every signed transport enclosure against the
            # exhaustive menu extrema. No oracle internals in the bound.
            l,u=simple(e,a,b)
            nw=1
            for v,w in e.bounds:nw*=w-v+1
            full=assess(e,a,b,complete=(True,True),boxes=2*nw+1)
            assert full.sharp and l<=full.lower<=full.upper<=u
            frozen=tuple(w for v,w in e.bounds)
            target=[frozen[k]for k in s]
            scalar=min(sum((p+h)*v for p,h,v in zip(e.weights,r,target))for r in hull)
            assert scalar==2*sum(e.weights)*direct(target,e.weights)[0]
            totals.update(cases=1,one_point=int(l==u),exact_envelope=int(l==full.lower and u==full.upper),
                          capacity_candidates=c+d,world_allocations=len(hull),charged=meta['charged'],
                          dp_boxes=tally.work.boxes,dp_cells=tally.work.cells)
            dig.update(f'{upper},{neg},{l},{u},{full.lower},{full.upper}\n'.encode('ascii'))
    return dict(total=totals,digest=dig.hexdigest())


if __name__=='__main__':
    if len(sys.argv)==1:
        print(suite(dict.fromkeys(('small','delivery'),'public'),{'small':32,'delivery':20}))
    else:
        split=json.loads(Path(sys.argv[1]).read_bytes())
        mode=sys.argv[2]
        if mode=='sealed':q=suite(split[mode],dict(small=4096,delivery=1024))
        elif mode=='pilot':q=suite(dict.fromkeys(('small','delivery'),split['pilot']),dict(small=160,delivery=40))
        else:raise ValueError('mode')
        print(json.dumps(q,sort_keys=True,separators=(',',':')))
