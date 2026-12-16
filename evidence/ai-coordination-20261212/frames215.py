"""Small independent post-state and prefix challenges for a fixed shared draw.

These exercise sufficient conditions. The strong read-set version includes
explicit order, absence and every resource. The local version requires a
single effect and identical local input. Both consult the current eligibility
and never copy a past vote. Neither is a claim of necessity.
"""
from collections import Counter
from dataclasses import dataclass, replace
from random import Random
import sys

@dataclass(frozen=True)
class Job:
    label: int
    stock: int
    claim: int

@dataclass(frozen=True)
class View:
    jobs: tuple
    funds: int
    viewer: int
    event: int
    rights: int
    clock: int
    cursor: int

    def locate(self, k):
        return next(j for j in self.jobs if j.label == k)

    def legal(self, k, rule):
        if len({j.label for j in self.jobs}) != len(self.jobs):return False
        return (self.rights & (1<<k) and self.clock > 0 and
                (rule!='credit' or self.funds>=self.locate(k).claim))

def result(s,k,rule):
    """Fresh application. Mutate only by semantic identity."""
    assert s.legal(k,rule)
    j=s.locate(k)
    stock=j.stock - j.claim
    if rule=='absent':
        if not any(x.stock>3 for x in s.jobs if x!=j):stock+=2
    if rule=='credit':stock+=s.funds
    if rule=='random':stock+=s.cursor
    if rule=='remote':stock+=s.jobs[-1].stock
    if rule=='clock':stock+=s.clock
    return replace(s, jobs=tuple(replace(x,stock=stock) if x.label==k else x for x in s.jobs),
                   cursor=s.cursor+(rule=='random'),funds=s.funds-(rule=='credit')*j.claim)

def terminal(s):
    return 3*s.funds+sum((i+1)*x.stock for i,x in enumerate(s.jobs))

def replay(a,after,b,k):
    return replace(b,jobs=tuple(after.locate(k) if x.label==k else x for x in b.jobs),
                   cursor=b.cursor+(after.cursor-a.cursor), funds=b.funds+(after.funds-a.funds))

def local(s,k,rule):
    return s.viewer,s.event,s.locate(k),rule

def footprint(s,k,rule):
    reads=[s.viewer,s.event,s.locate(k).stock,s.locate(k).claim,k,rule,s.rights,s.clock]
    if rule=='absent':reads.append(frozenset((j.label,j.stock)for j in s.jobs))
    if rule=='remote':reads.append(s.jobs[-1])
    if rule=='credit':reads.append(s.funds)
    if rule=='random':reads.append(s.cursor)
    return tuple(reads)

def probe(seed):
    g=Random(seed)
    stats=Counter()
    n=g.randrange(2,7)
    k=g.randrange(n)
    jobs=tuple(Job(i,g.randrange(0,6),g.randrange(1,4))for i in range(n))
    a=View(jobs,10,g.randrange(3),g.randrange(5),(1<<n)-1,3,1)
    b=replace(a,jobs=tuple(reversed(jobs)),funds=4)
    for kind in ('local','credit','absent','remote','clock','random'):
        paid=result(a,k,kind)
        m=(k+1)%n
        mutated=lambda idx,v:tuple(replace(j,stock=v)if j.label==idx else j for j in b.jobs)
        for case,target in [
            ('order',b), ('same',a), ('change',replace(b,jobs=mutated(m,9))),
            ('alias',replace(b,jobs=(jobs[k],)+b.jobs)), ('unpaid',b),
            ('different',replace(b,jobs=mutated(k,7))), ('expired',replace(b,clock=0)),
            ('moment',replace(b,clock=2)), ('view',replace(b,viewer=b.viewer+1)),
            ('event',replace(b,event=b.event+1)), ('rights',replace(b,rights=b.rights^(1<<k))),
            ('cut',replace(b,funds=0)), ('cursor',replace(b,cursor=2))]:
            stats['challenges']+=1
            valid=case!='unpaid' and target.legal(k,kind)
            if not valid:
                stats['ineligible']+=1
                continue
            expected=result(target,k,kind)
            assembled=replay(a,paid,target,k)
            # A matched local frame and a verified read trace are
            # independently sufficient here. The implementation uses the
            # conservative one-sector subset, with globals as extra guards.
            one=kind=='local' and local(a,k,kind)==local(target,k,kind)
            two=footprint(a,k,kind)==footprint(target,k,kind)
            for label,ok in (('local',one),('read',two),('both',one and two)):
                if ok:
                    assert assembled==expected
                    assert terminal(assembled)==terminal(expected)
                    stats[label]+=1
            if a.locate(k)==target.locate(k) and a.viewer==target.viewer and a.event==target.event:
                if assembled!=expected:
                    stats['unsafe_'+kind]+=1
                if assembled==expected and terminal(assembled)!=terminal(paid):
                    stats['stale_total']+=1
        # Each row is a separate challenge. The three assertions compare
        # hypotheses over that row, not extra trials of the decision.
    return stats

def prefix(seed):
    # Exact finite budget with rollback. Interrupted work costs money.
    g=Random(seed^0x31773311)
    gate=g.randint(4,30)
    width=g.randint(2,min(gate,6))
    work=[[(g.randint(1,9),g.randint(0,6),g.randint(-23,49))
           for _ in range(width)]for _ in range(96)]
    def run(on):
        left=96
        votes=[]
        history=[]
        for d,items in enumerate(work):
            if left<gate:break
            ballot=[]
            for j,(charge,read,value) in enumerate(items):
                cost=charge-min(charge-1,read) if on and j else charge
                if cost>left:
                    return 96,history,votes,True
                left-=cost
                history.append((d,j,value,96-left))
                ballot.append(value)
            votes.append(tuple(ballot))
        return 96-left,history,votes,False
    a,b=run(False),run(True)
    assert b[2][:len(a[2])]==a[2] and b[0]<=96
    for x,y in zip(a[1],b[1][:len(a[1])],strict=True):
        assert x[:3]==y[:3] and x[3]>=y[3]
    return Counter(panels=1,old=len(a[2]),extra=len(b[2])-len(a[2]),truncated=int(b[3]))

def negative():
    # Overlap without harm, blind stores without commutation.
    assert 2 % 2 == 0 % 2 and [1,2][-1]!=[2,1][-1]
    # Two individually affordable promises, or a debit before the credit.
    feasible=lambda start,costs:all(start>=sum(costs[:i+1])for i in range(len(costs)))
    assert feasible(10,[6]) and not feasible(10,[6,6])
    assert not feasible(5,[6,-3]) and feasible(5,[-3,6])
    # A single remaining charge saved cannot pay for two evicted reads.
    assert 1+0+0<0+1+1
    def run(first,adaptive):
        left=96
        result=[]
        for cost in (first,44 if adaptive and 96-first>=68 else 30,30):
            if left<cost:break
            result.append(cost)
            left-=cost
        return result
    assert len(run(30,True))==3 and len(run(26,True))==2 and len(run(26,False))==3
    a,b,c=(5,1),(1,6),(4,2)
    worst=lambda x,y:max(range(2),key=lambda i:x[i]+y[i])
    assert worst(a,b)!=worst(a,c)
    x,y,z=(10,0),(0,10),(10,0)
    assert sorted(y)==sorted(z) and min(map(sum,zip(x,y)))!=min(map(sum,zip(x,z)))
    # The changed block may be read by the initial score or another block.
    cross=lambda a,b:a+b*a
    assert cross(3,5)!=cross(2,5)+1

def audit(seeds):
    negative()
    stats=Counter()
    for seed in seeds:
        stats.update(probe(seed))
        stats.update(prefix(seed))
    assert stats["local"]>=stats["both"]>0 and stats["read"]>=stats["both"]
    assert all(stats["unsafe_"+x]for x in ("credit","absent","remote","clock","random"))
    assert stats["stale_total"] and stats["truncated"] and stats["extra"]
    return dict(stats)

if __name__=="__main__":
    if not __debug__:raise RuntimeError("assertions required")
    print(audit(Random(42215).sample(range(2**32),int(sys.argv[1])if sys.argv[1:]else 512)))
