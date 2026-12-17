"""Private cohorts and independent, unit-expanded score checks.

Only salts, never conclusions, flow from the private side into case creation.
The small public fixtures live in tests/portable_reports.py.
"""
from collections import Counter
from fractions import Fraction as Q
from itertools import product
import hashlib,json,random,sys
from pathlib import Path

if not __debug__:raise RuntimeError("assertions required")
root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'tools'))
from strategy_lab.reports import Evidence,assess


def group(seed,kind,i):
    return random.Random(int.from_bytes(hashlib.sha256(f"{seed}#{kind}#{i}".encode()).digest(),"big"))


def exact_case(r):
    size=r.randint(2,7)
    w=tuple(r.randint(1,5)for i in range(size))
    n=r.randint(1,12)
    u=r.randint(0,min(n,5))
    vals=[r.randint(-26,24)for _ in range(n)]
    intervals=tuple((v,v+(r.randint(1,3)if j<u else 0))for j,v in enumerate(vals))
    variants=r.randint(1,9)
    available=[tuple(r.randrange(n)for i in w)for j in range(variants)]
    if len(available)>1 and r.randrange(4)==0:available[-1]=available[0]
    old=available[:r.randint(1,variants)]
    new=available if r.randrange(3) else available[r.randrange(variants):]
    return Evidence(w,intervals),old,new,dict(charged=n-u)


def delivery(r):
    # Two shops need dispatch in the same shift. Hire each route at most
    # once before the report, including across mutually exclusive reports.
    # Each shift has the same three physical actions (0 waits). A hired
    # route may still run late and miss its reward. One vehicle cannot
    # fulfill two orders. A late report never creates an earlier decision.
    capacity=r.randint(0,8)
    cost=(0,r.randint(1,5),r.randint(1,5))
    issued=r.randint(0,3)
    locked=r.randint(0,3)
    timely=issued<=locked
    deadline=(0,r.randint(1,4),r.randint(1,4))
    values=(0,r.randint(6,17),r.randint(6,17))
    hold=r.randint(-2,2)
    rights=bool(r.getrandbits(1))
    view=(0,0,1,1)if timely and rights else (0,)*4
    w=tuple(r.randint(1,4)for _ in view)
    base=[]
    receipts=[]
    for i in range(4):
        times=(0,r.randint(1,5),r.randint(1,5))
        state=[]
        for j in range(3):
            if not j:income=hold
            else:income=values[j]if locked+times[j]<=deadline[j]else -r.randint(1,7)
            state.append(len(base))
            base.append(income)
        receipts.append(state)
    table=[]
    ids={}
    def plan(orders):
        reserve=sum(cost[j]for j in set(orders))
        if reserve>capacity:return None
        row=[]
        for i,j in enumerate(orders):
            t=(receipts[i][j],reserve)
            if t not in ids:
                ids[t]=len(table)
                table.append(base[t[0]]-reserve)
            row.append(ids[t])
        return tuple(row)
    old=[row for j in range(3)if(row:=plan((j,)*4))is not None]
    new=[row for f in product(range(3),repeat=max(view)+1)
         if(row:=plan(tuple(f[z]for z in view)))is not None]
    assert set(old)<=set(new)
    # Independently enumerate observable choices and payments without
    # using the decoder, charging both bookings on a mixed dispatch.
    reference=set()
    for u,v in product(range(3),repeat=2):
        if u!=v and (not timely or not rights):continue
        fee=cost[u]+(0 if v==u else cost[v])
        if fee>capacity:continue
        reference.add(tuple(base[3*i+(u if i<2 else v)]-fee for i in range(4)))
    assert reference=={tuple(table[c]for c in row)for row in new}
    # Observed data are primitive route results. A common route result
    # with a different deterministic booking fee is represented here by
    # its terminal ID. A missing result is selected only where the ID
    # has a unique fee, avoiding false interval independence.
    uses=Counter(i for i,fee in ids)
    pool=[v for (i,fee),v in ids.items()if uses[i]==1]
    pending=set(r.sample(pool,min(len(pool),r.randint(0,3))))
    bounds=tuple((v-1,v+1)if i in pending else (v,v)for i,v in enumerate(table))
    return Evidence(w,bounds),old,new,dict(charged=12-len(pending),delivery=1,eligible=int(timely and rights),
                                        delayed=int(not timely),not_permitted=int(not rights),
                                        buys_both=int(cost[1]+cost[2]<=capacity))


def large_case(r):
    n=r.randint(22,64)
    size=r.randint(17,32)
    w=tuple(r.randint(1,6)for _ in range(size))
    u=r.randint(8,n//2)
    intervals=tuple((v,v+(r.randint(20,125)if i<u else 0))
                    for i,v in enumerate(r.choices(range(-110,130),k=n)))
    options=[tuple(r.randrange(n)for _ in w)for _ in range(r.randint(3,10))]
    return Evidence(w,intervals),options[:r.randint(1,len(options)-1)],options,dict(charged=n-u)


def trunc(a,b):
    return int(Q(a,b))


def direct(vals,masses):
    # Sort actual occurrences within each of four identical copies.
    copies=sorted(v for v,w in zip(vals,masses)for _ in range(4*w))
    k=len(copies)//4
    full=sum(copies)
    low=sum(copies[:k])
    score=Q(full+4*low,8*k)
    unscaled=trunc(full,4*k)+trunc(low,k)
    integer=(abs(unscaled)+1)//2*(-1 if unscaled<0 else 1)
    return score,integer


def evaluate(panel,old,new,point):
    def vector(rows):
        return [direct(tuple(point[j]for j in v),panel.weights)for v in rows]
    return vector(old),vector(new)


def paired(table):
    a,b=table
    return [max(v[j]for v in b)-max(v[j]for v in a)for j in range(2)]


def charge(count,tag,result):
    count[tag+'.'+result.status]+=1
    for a in ('scores','boxes','pairs','cells'):
        count[tag+'.'+a]+=getattr(result.work,a)
    count[tag+'.max_slots']=max(count[tag+'.max_slots'],result.work.max_slots)


def verify(e,old,new,v,native,truth,exact):
    lower,upper=truth
    assert v.lower<=lower<=upper<=v.upper
    for q in (v.least,v.greatest):
        assert len(q.completion)==len(e.bounds)and all(
            lo<=x<=hi for (lo,hi),x in zip(e.bounds,q.completion))
        a,b=evaluate(e,old,new,q.completion)
        j=int(native)
        assert a[q.before][j]==max(p[j]for p in a)
        assert b[q.after][j]==max(p[j]for p in b)
        assert q.gap==b[q.after][j]-a[q.before][j]
    assert v.lower<=v.least.gap<=v.greatest.gap<=v.upper
    if exact:
        assert lower<=v.least.gap<=v.greatest.gap<=upper
        if v.sharp:assert (lower,upper)==(v.lower,v.upper)

def audit_one(kind,r,stats):
    gen=dict(small=exact_case,delivery=delivery,large=large_case)[kind]
    e,old,new,meta=gen(r)
    exact=kind!='large'
    stats['cases']+=1
    stats.update(meta)
    assert 0<=meta['charged']<=96
    stats['max_charged']=max(meta['charged'],stats['max_charged'])
    stats['new_rows']+=len(new)
    stats['old_rows']+=len(old)
    nested=set(old)<=set(new)
    stats['nested']+=int(nested)
    p,q=r.randrange(len(old)),r.randrange(len(new))
    if exact:points=product(*(range(a,b+1)for a,b in e.bounds))
    else:
        points=[tuple(t[j]for t in e.bounds)for j in range(2)]+[
                   tuple(r.randint(a,b)for a,b in e.bounds)for _ in range(6)]
    values={('menu',j):[]for j in range(2)}|{('single',j):[]for j in range(2)}
    fresh=[]
    for x in points:
        table=evaluate(e,old,new,x)
        stats['oracle_scores']+=len(old)+len(new)
        stats['completions']+=1
        gap=paired(table)
        for j in range(2):
            values['menu',j].append(gap[j])
            values['single',j].append(table[1][q][j]-table[0][p][j])
            if nested:assert gap[j]>=0
    stats['strict_revealed']+=int(nested and min(values['menu',0])>0 and exact)
    stats['strict_wasted']+=int(nested and max(values['single',0])<0 and exact)
    stats['null_ideal']+=int(nested and max(values['menu',0])==0 and exact)
    stats['missing_matters']+=int(len(set(values['menu',0]))>1)
    stats['rounded_erases']+=int(any(v and not z for v,z in zip(values['menu',0],values['menu',1])))
    stats['sign_reversal']+=int(any(v*z<0 for v,z in zip(values['menu',0],values['menu',1])))
    for label,(a,b)in [('menu',(old,new)),('single',([old[p]],[new[q]]))]:
        for j in range(2):
            v=values[label,j]
            truth=min(v),max(v)
            name=label+('I'if j else'Q')
            def run(suffix,boxes,cells):
                return_value=assess(e,a,b,complete=(True,True),rounded=bool(j),boxes=boxes,cells=cells)
                charge(stats,name+suffix,return_value)
                assert return_value.work.cells<=cells and return_value.work.boxes<=boxes
                verify(e,a,b,return_value,j,truth,exact)
                return return_value
            plain=run('.corner',1,0)
            stage=run('.restricted',3,(0 if kind=='large'and label=='menu'else 180000))
            assert plain.lower<=stage.lower<=stage.upper<=plain.upper
            if not j and label=='single'and exact:assert stage.sharp
            if stage.lower>plain.lower or stage.upper<plain.upper:stats[name+'.improved']+=1
            if exact:
                full=run('.full',2*len(v)+1,0)
                assert full.sharp
                if label=='single'and j==0:
                    # One-box, two-direction dynamic program. Supports
                    # multiple occurrences, including in different worlds.
                    direct_pair=run('.dp',1,180000)
                    assert direct_pair.sharp
                    assert (direct_pair.lower,direct_pair.upper)==(full.lower,full.upper)
            elif not j and label=='single':
                # Large non-enumerable boxes. The independent samples only
                # falsify bounds. They cannot certify tightness.
                if r.randint(0,15)==0:
                    dp=run('.bigpair',1,7000000)
                    assert dp.sharp
            fresh.append([name,str(stage.lower),str(stage.upper),str(truth[0]),str(truth[1])])
    return fresh


def benchmark(seeds,sizes):
    out={}
    for kind,n in sizes.items():
        stats=Counter()
        output=hashlib.sha256()
        for i in range(n):
            item=audit_one(kind,group(seeds[kind],kind,i),stats)
            output.update(json.dumps(item,separators=(',',':')).encode())
        out[kind]=dict(total=stats,hash=output.hexdigest())
    return out


if __name__=='__main__':
    if len(sys.argv)==1:
        seeds=dict.fromkeys(('small','delivery','large'),'public-check')
        print(json.dumps(benchmark(seeds,dict(small=20,delivery=10,large=3)),sort_keys=True))
    elif len(sys.argv)==3:
        mode=sys.argv[2]
        split=json.loads(Path(sys.argv[1]).read_bytes())
        if mode=='pilot':
            seeds=dict.fromkeys(('small','delivery','large'),split['pilot'])
            result=benchmark(seeds,dict(small=160,delivery=40,large=12))
        elif mode=='sealed':
            result=benchmark(split['sealed'],dict(small=4096,delivery=1024,large=512))
        else:raise ValueError('mode')
        print(json.dumps(result,sort_keys=True,separators=(',',':')))
    else:raise ValueError('usage')
