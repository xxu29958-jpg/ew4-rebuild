"""Recover ordered intent, actual commands and replies under a common follow-up policy."""
from collections import Counter,defaultdict
from pathlib import Path
import json, runpy, sys
if not __debug__:
    raise RuntimeError("enable checks")
local = Path(__file__).resolve().parent
base = Path(sys.argv[1]).resolve() if len(sys.argv)>1 else local
prior = Path(sys.argv[2]).resolve() if len(sys.argv)>2 else base
sys.path[:0] = [str(prior),str(base),str(base.parents[1]/"tools")]
from state147 import types
from results152 import packet
from tails189 import read
from checks200 import wide, narrow
commitment = runpy.run_path(str(base/"verify-support198.py"))["commitment"]


def home_state(side, initial, info, ids, stock):
    quote, rows = side
    group = {k:[types[k](0,*z) for z in v]for k,v in rows.items()if k!='U'}
    (start,), (order,), (end,) = (group[t]for t in 'INF')
    assert (start.seat,start.round)==(order.seat,order.round)
    assert start.source == initial and str(order.info)==info
    assert start.rng == group["H"][0].rng
    assert len({x[0] for x in quote})==len(quote)
    assert order.nodes==sum(x[1]for x in quote)<=96 and quote[order.choice][-1]==1
    assert [r[0]for r in quote]==ids
    selected, = [r[0]for r in quote if r[-1]]
    stamp,_,orders,role=stock[selected]
    lead,digest=commitment(orders,role)
    assert lead==order.front and stamp==digest
    assert (lead, order.mission, order.target) in {(d.sector,d.mission,d.target)for d in group["D"]}
    assignments=group.get('R',[])
    assert len({r.uid for r in assignments})==len(assignments)==sum(t.count for t in group['D'])
    assert all(r.authority and r.eligible and r.sector==r.received for r in assignments)
    for d,(fields,units,_) in zip(sorted(group['D'],key=lambda d:d.sector),sorted(orders),strict=True):
        assert list(d[2:12])==fields[:3]+fields[7:9]+fields[3:7]+[fields[9]]
        assert sorted(units)==sorted(x.uid for x in assignments if x.sector==d.sector)
    assert rows['U']==[[ids.index(i),int(i==selected),*stock[i][3]]for i in ids if stock[i][3]]
    sent=[p for p in group['P']if p.command>=0]
    for p,a in zip(sent,group['A'],strict=True):
        assert p.tick<a.tick and a.ok
        assert (p.command,p.src,p.dst,p.card,p.sourceuid)==(a.command,a.src,a.dst,a.card,a.uid)
        assert a.command!=1 or a.uid==a.newuid
    assert end.applied==len(sent) and not end.rejected and end.why=="advanced" and end.first==group['J'][0].digest
    return selected,group


def following(outputs):
    result={}
    tally=Counter()
    for j,key,r in outputs:
        assert (j,key)not in result and len(key)==64
        side={t:[packet[t](*row) for row in v] for t,v in r.items()}
        (start,),(end,),(stop,)=(side[t]for t in 'IEF')
        assert start.tick==0 and end.tick==stop.tick and stop.why=="player"
        assert stop.reviews==len(side['N']) and stop.episodes==len(side['B'])
        assert all(0<=n.nodes<=96 for n in side['N'])
        assert stop.paid==sum(n.nodes for n in side['N']) and stop.count==len(side['A'])
        assert [(b.turn,b.seat)for b in side['B']]==[(n.turn,n.seat)for n in side['N']]
        assert all(b.seat!=stop.seat for b in side['B'])
        tally.update(orders=stop.count, reviews=stop.reviews, nodes=stop.paid)
        result[j,key]=side
    assert len(result)==31 and tally==Counter(orders=14355,reviews=957,nodes=79841)
    return result


def losses(home,other,opponent=None):
    seat=home['N'][0].seat
    launches=[a for a in home['A']if a.command==3 and a.opponent and a.other>=0 and a.other!=seat
              and (opponent is None or a.other==opponent)]
    replies=[a for a in other['A']if a.command==3 and a.other==seat and (opponent is None or a.seat==opponent)]
    return (len(launches),len(replies),
            sum(x.own_loss for x in launches)+sum(x.other_loss for x in replies),
            sum(x.other_loss for x in launches)+sum(x.own_loss for x in replies),
            sum(x.newuid!=x.opponent for x in replies),sum(x.newuid!=x.opponent for x in launches))


def pairs():
    results=read(local,"orders201")
    offers=read(local,"choices201")
    before,updated,*_=narrow(read(prior,"paths200"))
    _,after=wide(read(prior,"wide200"))
    baseline={(j,m,t):r for j,m,t,_,r in read(base,"wide185")["rows"] if m}
    for j,m,t,_,_,r,*_ in read(base,"release186")["panels"]:
        baseline[j,m,t]=r
    expected=[(3,255,11),(3,751,11),(7,863,11)]+[(7,m,11) for m in (127,254,508)]
    expected+=sorted(k for k,v in updated.items() if not next(r[-1]for r in v[1]["offers"] if r[0]==before[k].winner))
    assert len(expected)==30
    responses=following(results['responses'])
    used=set()
    cases=[]
    for n,(key,item) in enumerate(zip(expected,results['groups'],strict=True)):
        j,m,t,initial,source,arms=item
        assert key==(j,m,t) and len(source)==len(initial)==64
        raw,info,stock=offers[str(j)]
        assert raw==initial and len(stock)==13
        for stamp,flag,orders,role in stock:
            assert commitment(orders,role)[1]==stamp
        ids=[i for i in range(13) if (t==11 if i==8 else (m>>(i-int(i>8)))&1)]
        assert len(ids)==m.bit_count()+int(t==11)
        outcome=[]
        for b,side in enumerate(arms):
            candidate,z=home_state(side,initial,info,ids,stock)
            if n<3:
                old=baseline[key]
                assert (z['N'][0].nodes,candidate)==((old[0],old[5]) if b==0 else (after[key][0],after[key][2]))
            else:
                x=before[key]
                assert side[0]==(updated[key][1]['offers'] if b else
                                 [[i,*v,int(i==x.winner)] for i,v in x.market.items()])
            end=z['F'][0]
            used.add((j,end.digest))
            follow=responses[j,end.digest]
            assert follow["I"][0].rng==end.rng
            assert follow['F'][0].seat==z['I'][0].seat and (end.round,end.next)==(follow['B'][0].turn,follow['B'][0].seat)
            outcome.append((candidate,z,follow))
        assert outcome[0][1]['I']==outcome[1][1]['I']
        assert (outcome[0][0]==outcome[1][0])==(3<=n<6)
        cases.append((key,outcome))
    assert used==responses.keys()
    return cases


def audit(records):
    def reply_commands(group):
        return [(e.seat,e.command,e.src,e.dst,e.card,e.uid)for e in group['A']]
    total=Counter()
    for n,(k,sides) in enumerate(records):
        (i,x,a),(j,y,b)=sides
        total.update(actions=len(x['A'])+len(y['A']), selected=i!=j, reserves=len(x.get('R',[]))+len(y.get('R',[])),
                     plans=x['D']!=y['D'], assigned=x.get('R',[])!=y.get('R',[]), orders=x['A']!=y['A'],
                     actual=[z[2:6]+(z.uid,)for z in x['A']]!=[z[2:6]+(z.uid,)for z in y['A']],
                     opponents=reply_commands(a)!=reply_commands(b), outcome=losses(x,a)!=losses(y,b), goals=x['N'][0].target!=y['N'][0].target,
                     rng=x['F'][0].rng!=y['F'][0].rng, last=a['E'][0].rng!=b['E'][0].rng)
        if 3<=n<6:
            assert x['A']==y['A'] and x['F']==y['F'] and a==b
        if n==24:
            assert (i,j)==(8,5) and x["D"]==y["D"] and x["R"]==y["R"]
            assert losses(x,a,5)[2:]==(121,93,2,0) and losses(y,b,5)[2:]==(163,119,0,0)
        if n==10:
            assert (i,j)==(11,8)
            assert all([(r.dst,r.owner,r.newowner)for r in u['A']if r.cities]==[(4647,6,2)]for u in (x,y))
    assert total['actions']==1400 and total['reserves']==386 and total['selected']==27
    assert (total["plans"],total["assigned"],total["actual"],total["opponents"])==(26,19,19,18)
    return total


if __name__=='__main__':
    records=pairs()
    print(audit(records))
    for index in (0,10,20,24,26):
        key,data=records[index]
        print(key,[(i,losses(s,t))for i,s,t in data])
