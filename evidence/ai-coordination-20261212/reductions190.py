"""Construct two threshold reductions and independently enumerate small instances."""
from collections import Counter
from itertools import combinations_with_replacement, permutations
from fractions import Fraction as F
if not __debug__:raise RuntimeError("enable assertions")

def reduction(items,target,upper):
    n=len(items)
    assert items and min(items)>0 and 0<target<sum(items)
    q=n+1
    N=4*q if upper else 2*n+1
    M=11*(sum(items)+target+N)
    S=sum(4*i*M+M for i in range(1,n+1))
    H=16*(q-1+S+target)+4
    if upper:
        pad=[-H]+[-H+4*N]*(q-1)+[0]*(n+3)
        scale=20*N
    else:
        pad=[-(N-1)-target-S]
        scale=1
    x=pad.copy()
    y=pad.copy()
    for i,d in enumerate(items,1):
        u=2*i*M
        x.extend([u*scale,(u+d)*scale])
        y.extend([u*scale,(u+M)*scale])
    z=[pad[0]]*(N-1)+([-H+2*N] if upper else [max(y)+2*N-2])
    assert len(x)==len(y)==len(z)==N
    return (x,y),z,F(1,2)if upper else 0

def score(x,w):
    m=int(F(sum(x),len(x)))
    b=int(F(sum(sorted(x*4)[:len(x)]),len(x)))
    value=m+w*(b-m)
    return int(value+F(1,2) if value>=0 else value-F(1,2))

def decisions(x,y):
    # All sorted submultisets meeting the column lower ranks.
    bottom=list(map(max,zip(sorted(x),sorted(y))))
    bag=Counter(x+y)
    row=[]
    def add(left):
        if len(row)==len(bottom):
            yield tuple(row)
            return
        for v in left:
            if bag[v]==0 or v<bottom[len(row)]:continue
            bag[v]-=1
            row.append(v)
            yield from add([z for z in left if z>=v])
            row.pop()
            bag[v]+=1
    yield from add(sorted(bag))

def verify(items,t,upper,full):
    (x,y),z,w=reduction(items,t,upper)
    menus=set(decisions(x,y))
    if full:
        actual={tuple(sorted(map(max,zip(x,v)))) for v in permutations(y)}
        assert actual==menus
    bound=-1 if upper else 10**9
    for a in menus:
        c=tuple(map(max,zip(a,z[::-1]if upper else z)))
        v=score(c,w)-score(a,w)
        bound=(max if upper else min)(bound,v)
    exists=t in {sum(k for j,k in enumerate(items)if (1<<j)&i)for i in range(1<<len(items))}
    assert (bound==(6 if upper else 0))==exists and (not upper or bound<=6)
    return len(menus),exists

if __name__=="__main__":
    total=Counter()
    for n in range(1,4):
        for items in combinations_with_replacement([1,2,4,5],n):
            for t in range(1,sum(items)):
                for upper in [False,True]:
                    full=(n==1 and upper)or (n<=2 and not upper)
                    size,hit=verify(items,t,upper,full)
                    total.update(cases=1,yes=hit,marginals=size,permutation=full)
    print(dict(total))
