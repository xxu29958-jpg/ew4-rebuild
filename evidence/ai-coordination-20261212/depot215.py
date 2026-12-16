"""Independent whole-state reference for shared_draw_test --cases.

This observer always computes direct transitions. A price is counted as
reusable only after matching earlier paid depots on the same scenario.
No C++ lookup, panel or risk implementation is imported.
"""
from collections import Counter
from pathlib import Path
import random
import subprocess
import sys

MASK=(1<<32)-1
def environment(seed,day):
    market=[]
    for zone in range(4):
        x=(seed+2654435769*day+2246822507*zone)&MASK
        t=((x^(x>>16))*2146121005)&MASK
        x=t^(t>>15)
        market.append((2+x%9,3+(x//16)%7,1+(x//512)%5,3+(x//8192)%7,zone>0 and x//262144%11==0, x//16777216%5==0))
    return market

def asset(seed,day,i):
    # Each contract starts with three credits. Reserve one or two
    # trucks at its own depot. The difference remains available later.
    g=environment(seed,day)
    need,shock,fine,closed,insured=zip(*(x[1:]for x in g))
    owned=[x[0]for x in g]
    home=(seed+i)%4
    owned[home]+=1+i
    credit=2-i
    def value(stock,money):
        return 3*money+sum(9*min(n,x)-max(n-x,0)*f-2*max(x-n,0) for n,x,f in zip(need,stock,fine))
    events=[z for z in range(4)if not closed[z]]
    def damage(stock,balance,z):
        y=stock.copy()
        loss=max(0,stock[z]-shock[z])
        compensation=int(insured[z] and loss<need[z] and balance>0)
        y[z]=loss+compensation
        return y,balance-compensation
    first=min(events,key=lambda z:value(*damage(owned,credit,z)))
    begin=value(owned,credit)
    short,credit=damage(owned,credit,first)
    patch=short.copy()
    change=int(patch[first]<need[first] and credit>0)
    patch[first]+=change
    supplier=next((j for j in events if patch[j]>need[j]),None)
    if supplier is not None and patch[first]<need[first]:
        patch[first]+=1
        patch[supplier]-=1
    if value(patch,credit-change)>value(short,credit):
        available,cash=patch,credit-change
    else:
        available,cash=short,credit
    after=value(available,cash)
    last=min(value(*damage(available,cash,z)) for z in events)
    total=min(begin,after)-max(after-last,0)//2
    return begin,total,[(j,owned[j],g[j][1:])for j in events]

def score(prices):
    def chop(k):
        return (1 if k>=0 else -1)*(abs(k)//len(prices))
    avg=chop(sum(prices))
    low=chop(sum(sorted(prices*4)[:len(prices)]))
    v=3*avg+low
    value=(1 if v>=0 else -1)*((abs(v)+2)//4)
    return avg,low,value

def solve(seed,share):
    # Screen and the first two responses are already paid by the time
    # both mandatory draws are upgraded. The two never hit the cap.
    fee=hits=0
    values=[]
    initial=[]
    cut=False
    for d in range(64):
        if d>=2 and 96-fee<18:break
        row=[]
        done=set()
        for i in range(2):
            start,total,regions=asset(seed,d,i)
            if not d:initial.append(start)
            if d<2:
                fee+=2+2*len(regions)
                assert fee<=96
            else:
                if fee>=96:
                    cut=True
                    break
                fee+=1
                if fee>=96:
                    cut=True
                    break
                for state in regions:
                    if share and state in done:
                        hits+=1
                    elif fee<96:fee+=1
                    else:
                        cut=True
                        break
                if cut or fee>=96:
                    cut=True
                    break
                fee+=1
                if fee+len(regions)>96:
                    fee=96
                    cut=True
                    break
                fee+=len(regions)
            row.append(total)
            done.update(state for state in regions if not state[2][-1])
        if cut:break
        values.append(row)
    scores=[[a,*score(list(col))]for a,col in zip(initial,zip(*values),strict=True)]
    winner=max((0,1),key=lambda i:(scores[i][-1],initial[i],-i))
    return [seed,int(share),fee,hits,len(values),winner,*scores[0],*scores[1],*sum(values,[])],cut

def run(exe,seeds):
    answer=subprocess.run([exe,"--cases"],input="".join(str(i)+"\n"for i in seeds),
                          encoding="utf8",capture_output=True,timeout=100,check=True)
    replies=iter(answer.stdout.splitlines())
    results=Counter()
    for seed in seeds:
        compared=[]
        for share in (0,1):
            got=list(map(int,next(replies).split()))
            expected,cut=solve(seed,share)
            if expected!=got:raise AssertionError((seed,share,expected,got))
            results[f"truncated_{share}"]+=cut
            results[f"nodes_{share}"]+=got[2]
            results[f"rounds_{share}"]+=got[4]
            results['read']+=got[3]
            compared.append(got)
        a,b=compared
        assert b[4]>=a[4] and a[14:]==b[14:len(a)]
        results["groups"]+=1
        results['longer']+=b[4]>a[4]
        results['winner_changed']+=a[5]!=b[5]
        results['lost_rounds']+=b[4]<a[4]
        if b[4]==a[4]:assert a[5:]==b[5:]
    assert next(replies,None) is None
    return dict(results)
if __name__=='__main__':
    if not __debug__:raise RuntimeError("assertions required")
    seeds=[0,1,MASK-1,MASK]
    seeds.extend(random.Random(20261216).sample(range(2,MASK-1),1020))
    print(run(Path(sys.argv[1]).resolve(),seeds))
