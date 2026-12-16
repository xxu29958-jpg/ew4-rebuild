"""Counterexamples to optimizing a single prefix or a relaxed balance."""
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab.resupply import Account, Step, Lot, verify, solve


def check(value):
    if not value:
        raise AssertionError("remaining budget or invoice")


def two(a, b, cash, stock=0, cap=5, discard=True):
    return Account(cash, stock, cap, (a, b), discard)


def expect(a, amount):
    ans = solve(a, 2000)
    check(ans.complete and ans.cost == amount)
    if amount is not None:
        check(verify(a, ans.receipt)[0] == amount)
    else:
        check(ans.receipt is None)
    return ans


# A cheaper seller also holds the only usable credit line tomorrow.
cash = (3, 2)
zero = (0, 0)
x = Lot(1, 2, (0, 2))
y = Lot(1, 3, (3, 0))
p = two(Step(zero, zero, 0, 1, 1, (x, y)), Step(zero, zero, 0, 1, 1, (x,)), cash)
check(expect(p, 5).receipt == ((1,), (0,)))
check(not solve(p, 0).complete)
check(not solve(p, 3).complete)

# A shared limit overlaps two local accounts. Do not spend it twice.
s = Step((0, 0, 0), (0, 0, 0), 0, 2, 2, (Lot(1, 2, (2, 0, 2)), Lot(1, 2, (0, 2, 2))))
expect(Account((2, 2, 3), 0, 2, (s,)), None)
expect(Account((2, 2, 4), 0, 2, (s,)), 4)
try:
    verify(Account((2, 2, 3), 0, 2, (s,)), ((0, 1),))
except ValueError:
    pass
else:
    raise AssertionError("infeasible receipt accepted")


def step(demand, *pairs):
    return Step((0,), (0,), 0, demand, 3, tuple(Lot(q, p, (p,)) for q, p in pairs))


# Pay a little more today, leaving just enough stock and cash for tomorrow.
p = two(step(2, (2, 2), (4, 3)), step(3, (1, 1), (3, 3)), (4,))
check(expect(p, 4).receipt == ((1,), (0,)))
for n in range(64):
    val = solve(p, n)
    check(val.spent <= n and (not val.complete or val.cost == 4))

# With no disposal the smaller initial consumption can prevent renewal.
p = step(4, (4, 10))
for waste, d, amount in ((False, 3, 20), (False, 1, None), (True, 1, 20)):
    expect(two(step(d, (4, 10)), p, (20,), discard=waste), amount)
expect(Account((2,), 0, 1, (step(1, (3, 2)),)), 2)
expect(Account((5,), 0, 5, (Step((0,), (3,), 0, 1, 1, (Lot(1, 3, (3,)),)),)), None)
expect(Account((), 1, 3, (), closing=1), 0)
expect(Account((), 1, 3, (), closing=2), None)
expect(two(Step((0,), (1,), 0, 0, 1, ()), Step((1,), (0,), 0, 0, 1, ()), (0,)), None)
# A cascade through many periods must not exhaust Python's recursion stack.
p = Account((0,), 0, 0, (step(0),) * 1100)
check(solve(p, 1099).receipt is None and solve(p, 1100).complete)
print("resupply: joint billing, cash sharing, no disposal, deadlines and interruption passed")
