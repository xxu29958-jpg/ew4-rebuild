"""Independent small-instance checks. Public default seeds, optional local lists.
Usage: python -B -I -S oracle236.py cost-program [seed-file]
"""
from collections import Counter
from itertools import product
from pathlib import Path
from random import Random
import json
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from strategy_lab.resupply import Step, Account, Lot, solve, verify


def check(value):
    if not value:
        raise AssertionError("invalid receipt or price certificate")


def generate(key):
    r = Random(key)
    n = r.randint(1, 3)
    cash = [r.randint(1, 17) for _ in range(n)]
    deposits = [r.randint(0, 4) for _ in range(n)]
    locked = [r.randint(0, cash[i] // 3) for i in range(n)]
    owner = r.randrange(n)
    locked[owner] += r.randrange(1 + cash[owner] - locked[owner])
    free = tuple(cash[i] + deposits[i] - locked[i] for i in range(n))
    tickets = r.randint(0, 5)
    cap = r.randint(3, 24)
    opening = r.randint(0, cap)
    target = r.randint(opening, cap)
    ceiling = r.randint(0, sum(free))
    offers = []
    scale = r.choice([1, 1, 2, 3])
    for i in range(n):
        group = [(scale * r.randint(1, 6), r.randint(0, 10)) for _ in range(r.randint(1, 3))]
        if r.randrange(6) == 0:
            group.append(group[0])
        offers.append(tuple(group))
    return target - opening, ceiling, tickets, free, offers


def request(job):
    need, cash, tickets, free, offers = job
    out = [0, need, cash, tickets, len(free)]
    for account, group in zip(free, offers):
        out.extend((account, len(group)))
        for lot in group:
            out.extend(lot)
    return " ".join(map(str, out))


def brute(job, limited):
    # No gcd, min-plus, monotone unit-price test or single-profile pruning.
    # Enumerate distinct physical residual states by number of orders.
    need, cash, tickets, free, offers = job
    if not need:
        return (0, 0), {-1}
    best, first = None, set()
    moves = [(purse, q, price) for purse, menu in enumerate(offers) for q, price in menu]
    frontier = {(0, free): set()}
    for step in range(1, 1 + (tickets if limited else need)):
        next_states = {}
        for (stock, balances), earlier in frontier.items():
            paid = sum(free) - sum(balances)
            for j, (wallet, q, price) in enumerate(moves):
                if balances[wallet] < price or paid + price > cash:
                    continue
                point = paid + price, step
                if best and best < point:
                    continue
                origin = earlier or {j}
                if stock + q >= need:
                    if best != point:
                        best, first = point, set()
                    first.update(origin)
                    continue
                remaining = list(balances)
                remaining[wallet] -= price
                next_states.setdefault((stock + q, tuple(remaining)), set()).update(origin)
        if not next_states:
            break
        frontier = next_states
    return best, first


def integer(answer, job, counts):
    floor, price, seen, *tail = answer
    check(len(tail) == 15)
    target = None
    for i, label in enumerate(("any", "limited", "work96")):
        status, cost, steps, first, work = tail[5*i:5*i+5]
        counts[label+"_work"] += work
        counts[label+"_max_work"] = max(counts[label+"_max_work"], work)
        if i < 2:
            target, initials = brute(job, i == 1)
        else:
            check(work <= 96)
            if status == 0:
                check((cost, steps, first) == (0, 0, -1))
                counts["interrupted"] += 1
                continue
        if target is not None:
            check(status == 2 and (cost, steps) == target and first in initials)
            counts[label+"_ok"] += 1
        else:
            check(status == 1 and (cost, steps, first) == (0, 0, -1))
            counts[label+"_no"] += 1
    counts["cases"] += 1
    counts["listings"] += seen
    if floor == 1:
        check(target is None)
        counts["proof_no"] += 1
    elif target is not None:
        check(price <= target[0])
        counts["tight"] += int(price == target[0])
        check((floor == 2) == (job[0] == 0))
    else:
        counts["loose_infeasible"] += 1


def scenario(key):
    r = Random(key)
    cap = r.randint(2, 9)
    stock = r.randint(0, cap)
    terminal = r.randint(0, cap // 2)
    n = r.randint(2, 4)
    grants = tuple((r.randint(0, cap + 3), r.randint(0, cap + 1)) for _ in range(n))
    control = (1, cap, terminal, n, *(v for t in grants for v in t))
    steps = []
    funds = (r.randrange(12), r.randrange(12), r.randrange(6, 22))
    for _ in range(n):
        credit = (r.randrange(4), r.randrange(4), 0)
        dues = (r.randrange(2), r.randrange(2), 0)
        lots = []
        for j in range(2):
            if r.randrange(8):
                p = r.randrange(1, 6)
                lots.append(Lot(r.randint(1, 5), p, (p if not j else 0, p if j else 0, p)))
        steps.append(Step(credit, dues, r.randrange(3), r.randrange(1+cap//2), r.randrange(1, 4), tuple(lots)))
    account = Account(funds, stock, cap, tuple(steps), bool(r.getrandbits(1)), terminal)
    return " ".join(map(str, control)), account, grants


def enumerate_orders(account):
    # All issuer sequences including permutations. No state merging, memo,
    # dominance or optimistic floor. No calls to the solver's replay function.
    paths = [(account.funds, account.stock, 0)]
    tests = 0
    for day in account.steps:
        after = []
        for ledgers, stock, paid in paths:
            cash = [a+b-c for a, b, c in zip(ledgers, day.credit, day.mandatory)]
            if min(cash) < 0:
                continue
            for count in range(day.tickets + 1):
                for purchases in product(day.offers, repeat=count):
                    tests += 1
                    available = list(cash)
                    value, fee = stock + day.inflow, paid
                    for lot in purchases:
                        value += lot.units
                        fee += lot.expense
                        for j, debit in enumerate(lot.debit):
                            available[j] -= debit
                    if min(available) < 0 or (value > account.capacity and not account.discard):
                        continue
                    left = min(account.capacity, value) - day.demand
                    if left >= 0:
                        after.append((available, left, fee))
        paths = after
    return min((cost for _, stock, cost in paths if stock >= account.closing), default=None), tests


def transfer(answer, panel, counts):
    _, a, fixed = panel
    valid = []
    for opening in range(a.capacity + 1):
        stock = opening
        for gain, charge in fixed:
            stock = min(a.capacity, stock + gain) - charge
            if stock < 0:
                break
        else:
            if stock >= a.closing:
                valid.append(opening)
    check(answer == ([2, min(valid)] if valid else [1, 0]))
    counts["opening_exists"] += bool(valid)
    optimal, tests = enumerate_orders(a)
    counts["cases"] += 1
    counts["ordered_tests"] += tests
    counts["known_good"] += optimal is not None
    for budget, group in ((96, "small"), (1000000, "complete")):
        proposal = solve(a, budget)
        check(proposal.spent <= budget)
        counts[group+"_spent"] += proposal.spent
        counts[group+"_max"] = max(counts[group+"_max"], proposal.spent)
        counts[group+"_states"] += proposal.states
        if proposal.cost is not None:
            check(verify(a, proposal.receipt)[0] == proposal.cost and optimal is not None and proposal.cost >= optimal)
            counts[group+"_witness"] += 1
        if proposal.complete:
            check(proposal.cost == optimal)
            counts[group+"_proved"] += 1
        else:
            check(budget == 96)
            counts["unresolved_with_route"] += proposal.cost is not None
        if optimal is not None:
            check(proposal.floor is not None and proposal.floor <= optimal)


def main():
    if len(sys.argv) not in (2, 3):
        raise ValueError("cost executable [seed file]")
    if len(sys.argv) == 3:
        data = [tuple(row.split()) for row in Path(sys.argv[2]).read_text("utf8").splitlines()]
        keys = [int(k) for name, k in data if name == "integer"]
        other = [int(k) for name, k in data if name == "transfer"]
        check(len(data) == len({k for _, k in data}) and keys and other)
    else:
        keys, other = range(100, 400), range(550, 630)
    jobs = [generate(k) for k in keys]
    sequence = [scenario(k) for k in other]
    lines = [request(j) for j in jobs] + [s[0] for s in sequence]
    result = subprocess.run([sys.argv[1]], input="\n".join(lines)+"\n", text=True, capture_output=True, check=True)
    answers = [list(map(int, s.split())) for s in result.stdout.splitlines()]
    check(len(lines) == len(answers) and not result.stderr)
    values, paths = Counter(), Counter()
    for x, y in zip(answers, jobs):
        integer(x, y, values)
    for x, y in zip(answers[len(jobs):], sequence):
        transfer(x, y, paths)
    print(json.dumps(dict(integer=values, transfer=paths), sort_keys=True))


if __name__ == "__main__":
    main()
