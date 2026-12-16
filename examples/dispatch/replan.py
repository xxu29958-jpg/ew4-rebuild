"""Check paired Relay reassignments from the portable review client.

Usage: relay_replan networks.txt > events.tsv
       python -I -B -S replan.py events.tsv
"""
from collections import Counter
from copy import deepcopy
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from strategy_lab.commitments import Posting
from strategy_lab.timeline import Cash, Leg, Snapshot, Transfer, project


def decode(value):
    if value < 0:
        return None
    m = []
    for _ in range(3):
        value, y = divmod(value, 41)
        m.append(y - 1)
    assert not value
    return m[::-1]


def active(m):
    return sum(1 << k for k, job in enumerate(m) if job >= 0)


class Fleet:
    def __init__(self, key, side, depot, cash):
        self.key, self.side = key, side
        self.locations = tuple((i, depot) for i in range(3))
        self.funds = (("bank", cash),)
        self.events, self.pending, self.prior = [], {}, {}
        self.served = self.late = self.beaten = self.reused = self.cycled = 0

    def receipt(self, tick, key, op, n):
        self.events.append(Cash("bank", Posting(tick,key,self.side,op,n)))

    def ship(self, day, k, job, origin, dest, fee, earliest, due, fare):
        assert k not in self.pending and fee > 0 and day < earliest <= due
        self.receipt(day,("bill",job),"pay",fee)
        self.events.append(Transfer(day, ("issue",job), self.side,k,job,"assign",origin))
        self.pending[k] = day,job,Leg(origin,dest,earliest),due,fare
        if k in self.prior:
            assert day >= self.prior[k]
            self.reused += 1
            self.cycled += day == self.prior[k]

    def depart(self, day):
        for k,(start, job, leg, _, _) in self.pending.items():
            if start == day:
                self.events.append(Transfer(day, ("send",job), self.side, k, job, "depart", leg=leg))

    def arrive(self, day, k, job, place, start, arrival, result):
        a,b,leg,due,fare = self.pending.pop(k)
        assert (start,job) == (a,b) and place == leg.end and day == arrival
        assert result in (0,1,2) and (arrival > due) == (result == 1)
        if not result:
            self.receipt(day,("fare",job),"credit",fare)
        self.served += not result
        self.late += result == 1
        self.beaten += result == 2
        for op in ("arrive","release"):
            self.events.append(Transfer(day,(op,job),self.side,k,job,op,place))
        self.prior[k] = day

    def audit(self, tick, state, vans):
        # Every accepted command, including both firms' reservations before
        # departure. No mid-trip release merely because an order is late.
        snapshot = Snapshot(self.key,self.side,len(self.events),tick,self.locations,self.funds,tuple(self.events))
        actual = project(snapshot,snapshot)
        cash,paid,earned,served,late,beaten = state
        assert (self.served,self.late,self.beaten) == (served,late,beaten)
        balance = actual.balances["bank"]
        assert balance.free == cash and balance.spent == paid and balance.credited == earned + min(7,tick)*6
        assert vans.keys() == actual.assets.keys()
        for k,(origin,job) in vans.items():
            v = actual.assets[k]
            if job == -1:
                assert v.free and v.place == origin and k not in self.pending
            else:
                start,item,leg,_,_ = self.pending[k]
                assert job == item == v.claim and not v.free and leg.start == origin
                if start == tick:
                    assert v.place == origin and v.leg is None
                else:
                    assert v.leg == leg and v.place is None
        return earned-paid


def audit(lines):
    rows = iter(lines)
    totals, diffs = Counter(), Counter()
    row = None

    def take(tag):
        nonlocal row
        if row is None:
            row = next(rows).split()
        if row[0] != tag:
            return None
        data = tuple(map(int,row[1:]))
        row = None
        return data

    def read(tag):
        p = take(tag)
        if p is None:
            raise ValueError(f"expected {tag}")
        return p

    def apply(fleets, turn, substituted=False):
        t,day,side,code,fee,before,nodes,predictions,catalogs,prev = read("Q")
        assert t == turn and day == t//2 and side == (initiative ^ (t%2))
        assert 0 <= nodes <= 96 and (nodes == 0) == substituted
        if substituted:
            assert not predictions and not catalogs and prev == -1
        totals.update(accepted=1, plans=not substituted, nodes=nodes, forecasts=predictions, catalogs=catalogs)
        totals["peak"] = max(nodes,totals["peak"])
        firm = fleets[side]
        card = decode(code)
        billed = 0
        for k,job in enumerate(card):
            if job < 0:
                continue
            event = read("D")
            assert event[:4] == (day,side,k,job) and job//5 == day
            firm.ship(day,*event[2:])
            billed += event[6]
            totals["assignments"] += 1
        already = sum((1 if c.posting.operation == "credit" else -1)*c.posting.amount
                      for c in firm.events if isinstance(c,Cash))
        assert before >= fee == billed and before - fee == firm.funds[0][1] + already
        if t%2:
            for actor in fleets:
                actor.depart(day)
        clock = day + t%2
        while (r := take("A")) is not None:
            assert t%2 and r[0] >= clock
            clock = r[0]
            fleets[r[1]].arrive(clock,*r[2:])
            totals.update(arrivals=1, served=r[-1]==0, late=r[-1]==1, beaten=r[-1]==2)
        if t%2 and t < 15:
            assert read("G") == (day+1,6) and clock == day+1
            for actor in fleets:
                actor.receipt(clock,("grant",clock),"credit",6)
        results = []
        for j in (0,1):
            a,b,*state = read("F")
            assert a == turn and b == j
            vans = {}
            for k in range(3):
                id_,slot,at,job = read("V")
                assert (id_,slot) == (j,k)
                vans[k] = at,job
            profit = fleets[j].audit(clock,state,vans)
            results.append((profit,*state[1:]))
        return results,active(card),decode(prev),code

    while (meta := take("I")) is not None:
        group,initiative,left,right,cash = meta
        assert group == totals["sessions"] and initiative in (0,1)
        actors = [Fleet(group,i,d,cash) for i,d in enumerate((left,right))]
        old = [None,None]
        alternatives,real = [],[]
        totals.update(sessions=1)
        for turn in range(16):
            side = initiative ^ (turn%2)
            prior = old[side]
            if 4 <= turn <= 11:
                t,j,mask,now,probes,legal,count,same,offered,shared,n,c,s,first,second,changed = read("R")
                assert (t,j) == (turn,side) and mask == (-1 if prior is None else active(prior))
                assert probes == 216 and 0 <= same <= count <= legal <= probes and 0 <= s <= c <= n
                assert s <= offered and (not offered or same)
                assert (first >= 0) == bool(c) and (second >= 0) == bool(s)
                assert bool(changed) == bool(s and mask != now)
                totals.update(reviews=1, quotes=probes, legal=legal, common=shared)
                category = ("unrecorded" if prior is None else "unavailable" if not same else
                            "not_proposed" if not offered else "unpaired" if not s else
                            "rerouted" if changed else "retained")
                totals[category] += 1
                if changed:
                    assert shared and first+second >= 0 and read("B") == (turn,)
                    # Branches inherit outstanding trips. Count inherited
                    # inventory separately, never as newly issued commands.
                    totals["inherited"] += sum(len(f.pending) for f in actors)
                    branch = deepcopy(actors)
                    alternate,assigned,_,order = apply(branch,turn,True)
                    assert assigned == mask
                    suffix = [order]
                    for tt in range(turn+1,16):
                        alternate,_,_,code = apply(branch,tt)
                        suffix.append(code)
                    assert read("E") == (turn,) and not any(f.pending for f in branch)
                    alternatives.append((turn,side,alternate,suffix,first,second))
            main,current,old[side],code = apply(actors,turn)
            real.append(code)
            if 4 <= turn <= 11:
                assert current == now
        assert read("Z") == (group,) and not any(f.pending for f in actors)
        totals.update(affected=bool(alternatives), recycled=sum(f.reused for f in actors),
                      immediate=sum(f.cycled for f in actors), primary_sent=sum(
                          f.served + f.late + f.beaten for f in actors))
        for turn,side,alt,suffix,first,second in alternatives:
            delta = [tuple(x-y for x,y in zip(main[i],alt[i])) for i in (side,1-side)]
            edge = delta[0][0]-delta[1][0]
            for who,values in zip(("chooser","other"),delta):
                for label,x in zip(("profit","paid","earned","delivered","late","beaten"),values):
                    diffs[who+"_"+label] += x
            diffs.update(gain=edge>0,loss=edge<0,tie=edge==0,estimated_tie=not (first+second),
                         changed_reply=real[turn+1]!=suffix[1], later=real[turn+2:]!=suffix[2:],
                         size_effect=first>0,identity_effect=second>0)
    n,us = read("TOTAL")
    assert totals["sessions"] == n and totals["reviews"] == n*8 and row is None and not list(rows)
    assert totals["arrivals"] == totals["assignments"] + totals["inherited"]
    assert totals["rerouted"] == sum(diffs[k] for k in ("gain","loss","tie"))
    assert totals["reviews"] == sum(totals[k] for k in
        ("unrecorded","unavailable","not_proposed","unpaired","retained","rerouted"))
    return {"receipts":dict(totals), "open_minus_restricted":dict(diffs), "engine_us":us}


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("enable assertions")
    with Path(sys.argv[1]).open(encoding="utf8") as stream:
        print(json.dumps(audit(stream),sort_keys=True))
