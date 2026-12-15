"""Audit the same first-decision inputs and the common successor policy."""
from collections import Counter
from pathlib import Path
import sys

if not __debug__:
    raise RuntimeError("enable assertions")
local = Path(__file__).resolve().parent
base = Path(sys.argv[1]) if len(sys.argv)>1 else local
extra = Path(sys.argv[3]) if len(sys.argv)>3 else base
sys.path[:0] = [str(extra),str(base),str(base.parents[1]/'tools')]
from checks201 import pairs, home_state, read, packet, losses
from verified204 import verify


def histories():
    cases = dict(pairs())
    replies = {(key[0],g['F'][0].digest):s for key,arms in cases.items() for i,g,s in arms}
    evidence = read(local,"orders205")
    assert evidence["observers"][1] == read(base,"orders201")["observers"][0]
    choices = read(base,"choices201")
    visits = read(extra,"visits204")
    tables = {tuple(k):v for k,n,p,last,v in visits}
    _,_,diff,changes = verify(base, visits)
    assert len(changes)==10
    for j,key,r in evidence["responses"]:
        assert (j,key) not in replies and len(key)==64
        s = {t:[packet[t](*row) for row in v] for t,v in r.items()}
        (start,),(end,),(stop,) = (s[t] for t in 'IEF')
        assert start.tick==0 and end.tick==stop.tick and stop.why=="player"
        assert stop.reviews==len(s['N']) and stop.episodes==len(s['B'])
        assert all(0<=n.nodes<=96 for n in s['N'])
        assert stop.paid==sum(n.nodes for n in s['N']) and stop.count==len(s['A'])
        assert [(b.turn,b.seat)for b in s['B']]==[(n.turn,n.seat)for n in s['N']]
        assert all(b.seat!=stop.seat for b in s['B'])
        replies[j,key]=s
    assert len(replies)==32
    fresh = []
    for k,(idx,rows) in zip(changes,evidence['groups'],strict=True):
        assert k==tuple(idx)
        j,m,t = k
        raw,info,stock = choices[str(j)]
        ids = [i for i in range(13) if (t==11 if i==8 else (m>>(i-int(i>8)))&1)]
        i,g = home_state((tables[k],rows),raw,info,ids,stock)
        first,old = cases[k]
        assert i!=old[0] and g['I']==old[1]['I']
        end, = g['F']
        s = replies[j,end.digest]
        assert s["I"][0].rng==end.rng and s["F"][0].seat==g["I"][0].seat
        assert (end.round,end.next)==(s["B"][0].turn,s["B"][0].seat)
        fresh.append((k,[old,(i,g,s)]))
    used = {(k[0],g["F"][0].digest) for k,sides in fresh for i,g,s in sides}
    assert all((j,key) in used for j,key,r in evidence["responses"])
    return fresh


def contrast(records):
    def orders(r):
        return [(z.command,z.src,z.dst,z.card,z.uid) for z in r['A']]
    tally=Counter()
    for k,((i,x,a),(j,y,b)) in records:
        tally.update(actions=len(y['A']), assigned=len(y.get('R',[])), plans=x['D']!=y['D'],
                     reserves=x.get('R',[])!=y.get('R',[]), actual=orders(x)!=orders(y),
                     replies=[(t.seat,*o) for t,o in zip(a['A'],orders(a),strict=True)]!=
                             [(t.seat,*o) for t,o in zip(b['A'],orders(b),strict=True)],
                     results=losses(x,a)!=losses(y,b), target=x['N'][0].target!=y['N'][0].target,
                     handoff=x['F'][0].rng!=y['F'][0].rng, end=a['E'][0].rng!=b['E'][0].rng)
    assert [tally[k] for k in ("actions","assigned","plans","reserves","actual","replies","results")] == [
        259,64,10,7,7,7,7]
    return tally


if __name__=="__main__":
    groups = histories()
    print(contrast(groups))
    for k,sides in groups:
        print(k, [(i,x['N'][0].target,losses(x,a))for i,x,a in sides])
