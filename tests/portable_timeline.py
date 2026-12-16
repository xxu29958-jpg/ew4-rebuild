"""Availability of real resources and conditional computation at the same epoch."""
from dataclasses import replace
from fractions import Fraction as Q
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab.commitments import Posting
from strategy_lab.computation import Probe, Reading, audit_computations
from strategy_lab.contingent import Preference
from strategy_lab.continuation import WorldSet
from strategy_lab.experiments import Step, audit_experiments
from strategy_lab.timeline import Cash, Leg, Snapshot, Transfer, project


def check(ok):
    if not ok:
        raise AssertionError("failed contract")


def reject(fn):
    try:
        fn()
    except ValueError:
        return
    raise AssertionError("accepted invalid batch")


def transfers():
    origin = Snapshot("map", "owner", 4, 1, (("van", "A"),), (("bank", 5),))
    due = Leg("A", "B", 4)

    def event(t, op, at=None, *, claim="first", leg=None):
        return Transfer(t, (claim, t, op), "owner", "van", claim, op, at, leg)

    def cash(t, id_, op, n):
        return Cash("bank", Posting(t, id_, "owner", op, n))

    def test(*events):
        return project(origin, origin, events)

    send = (event(1, "assign", "A"), event(1, "depart", leg=due), event(2, "invalidate"))
    live = replace(origin, revision=5, tick=3, history=send)
    release = event(4, "release", "B")
    receipt = event(4, "arrive", "B")
    reissue = event(4, "assign", "B", claim="next")
    before = project(live, live).assets["van"]
    check(not before.free and before.invalid and before.leg == due)
    reject(lambda: project(live, origin, ()))
    reject(lambda: project(live, live, (release,)))
    reject(lambda: project(live, live, (event(3, "arrive", "B"),)))
    reject(lambda: project(live, live, (event(4, "arrive", "A"),)))
    reject(lambda: project(live, live, (receipt, reissue)))
    reject(lambda: project(live, live, (receipt, release, event(4, "assign", "A", claim="next"))))
    reject(lambda: project(live, live, (receipt, release, event(4, "assign", "B"))))
    ready = (receipt, release, reissue, event(4, "depart", claim="next", leg=Leg("B", "C", 6)))
    check(project(live, live, ready).assets["van"].leg.end == "C")
    # Changing direction while moving requires an actual stop receipt.
    interrupt = event(3, "interrupt", "D", leg=due)
    new = (event(3, "release", "D"), event(3, "assign", "D", claim="relay"))
    reject(lambda: project(live, live, new))
    reject(lambda: project(live, live, (replace(interrupt, leg=Leg("A", "D", 5)), *new)))
    check(project(live, live, (interrupt, *new)).assets["van"].claim == "relay")
    reject(lambda: test(*send, event(3, "lost"), receipt))
    a, b, c = cash(1, 7, "pay", 4), cash(2, 8, "pay", 4), cash(2, 9, "credit", 3)
    reject(lambda: test(a, b, c))
    check(test(a, c, b).balances["bank"].free == 0)
    reject(lambda: test(a, c, c))
    reject(lambda: test(replace(send[0], owner="guest")))
    reject(lambda: test(replace(a, account="foreign")))
    reject(lambda: test(*send, receipt, release, reissue, cash(4, reissue.event, "pay", 1)))
    check(project(live, live).assets["van"] == before and test().balances["bank"].stock == 5)


def compute():
    keys = (0, 1, 2, 3)
    scope = WorldSet("state", "observations", "protocol", keys)
    masses = tuple((i, 1) for i in keys)
    risk = Preference(Q(1,2), Q(1,2))
    tasks = tuple(Probe(i, scope, tuple((k, Reading(1, (k >> i) & 1)) for k in keys)) for i in (0,1))
    rows = (("stop", tuple((i, 0) for i in keys)), ("use", tuple((i, 16 if i == 3 else -16) for i in keys)))

    def plan(expansions=40, panel=rows, probes=tasks, credit=2, pref=risk, price=1, grid=None):
        return audit_experiments(scope, masses, panel, probes, credit, preference=pref,
                                 price=price, expansions=expansions, grid=grid)

    exact = plan()
    check(exact.complete and exact.stop == 0 and exact.value == Q(1,2))
    check(exact.expected_ticks == Q(3,2) and exact.peak_ticks == 2)
    check(exact.witnessed == (Step(True,0), Step(True,1)))
    check(exact.policy.after(Reading(1,0)).step == Step(False,"stop"))
    check(exact.policy.after(Reading(1,1)).after(Reading(1,1)).step == Step(False,"use"))
    reject(lambda: exact.policy.after(Reading(1,2)))
    check(plan(credit=1).value == 0)
    for cap in (0, 1, 2):
        short = plan(expansions=cap)
        check(short.value <= exact.value <= short.ceiling and short.peak_ticks <= 2)
        check(set(exact.witnessed) <= set(short.possible))
    coarse = plan(grid=(-20,-10,0,10,20))
    check(coarse.value <= exact.value <= coarse.ceiling)
    ordered = tasks[:1] + (replace(tasks[1], requires=(0,)),)
    check(plan(probes=ordered).witnessed == (Step(True,0),))
    check(plan(probes=(replace(tasks[0], reserve=3),ordered[1])).value == 0)
    check(plan(probes=(), credit=0).complete)
    reject(lambda: plan(probes=tasks+tasks))
    reject(lambda: plan(grid=(-16,16)))
    reject(lambda: plan(price=-1))
    reject(lambda: plan(probes=(replace(tasks[0], panel=replace(scope, view="privileged")),)))
    # The mean value agrees with the existing, differently scoped evaluator.
    mean = audit_computations(scope, masses, rows, tasks, 2, price=1)
    check(mean.optimal.net == plan(pref=Preference(0)).value)
    # All authorized readings are identical but outcomes still differ.
    identical = (replace(tasks[0], readings=tuple((k,Reading(1,0)) for k in keys)),)
    check(plan(0, probes=identical).ceiling == 0)
    # A common random unpaid liability can reverse a risk comparison.
    check(risk.score((2,10),(1,1)) < risk.score((5,5),(1,1)))
    # Halving the tail probability reverses the order again.
    tail = Preference(Q(1,2), Q(1,4))
    check(tail.score((2,-8,10,0),(1,1,1,1)) < tail.score((5,-5,5,-5),(1,1,1,1)))
    check(risk.score((2,-8,10,0),(1,1,1,1)) > risk.score((5,-5,5,-5),(1,1,1,1)))
    # Conditional computation fees belong inside joint risk, not outside.
    check(tail.score((10,10,10,0),(1,1,1,1))-1 > tail.score((10,10,0,0),(1,1,1,1)))
    check(tail.score((10,10,8,-2),(1,1,1,1)) < tail.score((10,10,0,0),(1,1,1,1)))
    # A one-pass change of conditional preference would reverse a root order.
    check(risk.score((100,0,10),(2,1,1)) > risk.score((100,4,4),(2,1,1)))
    check(risk.score((0,10),(1,1)) < risk.score((4,4),(1,1)))


if __name__ == "__main__":
    transfers()
    compute()
    print("OK timeline, atomic batches, commitments, joint experiment fees and optimal starts")
