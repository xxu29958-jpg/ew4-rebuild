"""Compare two 96-node dispatch searches using the same contract book and evidence ledger."""
from collections import Counter, defaultdict
from fractions import Fraction
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from strategy_lab.batches import Batch, Charge, PanelRun, compare_reuse, integer_risk
from strategy_lab.competition import Decision, Entry
from strategy_lab.continuation import Objective


def decode(header, rows):
    name, *meta = header
    graph, seed, view, initial, arm, side, routes, screen, deep, final, count, draws = map(int, meta)
    assert side == seed % 2 and 1 <= routes <= 8 and arm in (0, 1)
    keys, entries, bills, charges, panels = {}, [], {}, [], []
    book = defaultdict(dict)
    for kind, *values in rows:
        if kind == "O":
            (i, load, carrier, fee, valid, stage, visits, cost, won, base, mean,
             tail, score, freight, left, signed, after) = values
            assert i == sum(map(len, book.values()))
            assert carrier not in book[load] and valid in (0, 1) and won in (0, 1)
            book[load][carrier] = fee, freight, after
            if not valid:
                assert load and carrier == 2 and fee == 4
                assert (cost, visits, won, left, signed, after) == (0, 0, 0, 3, -2, initial)
                continue
            assert carrier in ((0, 1) if load else (-1,))
            assert fee == (1 + (view + load + carrier) % 3 if load else 0)
            assert (left, signed) == (3 - fee, carrier) and after != initial
            key = keys[i] = load, carrier
            entries.append(Entry(key, stage, visits, cost, bool(won)))
            bills[key] = fee, base, mean, tail, score
        elif kind == "T":
            phase, i, draw, before, after, cap, cached, value, full, source = values
            assert full in (0, 1) and (source == -1 or arm == 1)
            charges.append(Charge(phase, keys[i], draw, before, after, cap, cached, value, bool(full),
                                  None if source == -1 else keys[source]))
        else:
            assert kind == "P" and values[-1] in (0, 1)
            panels.append(Batch(*values[:-1], bool(values[-1])))
    assert len(book) == routes and set(book[0]) == {-1} and screen == 2 * routes - 1
    for load, bids in book.items():
        if load:
            assert set(bids) == {0, 1, 2} and bids[0][0] != bids[1][0]
            assert bids[0][1:] == bids[1][1:] and bids[0][1] == bids[2][1]
    case = (name, graph, seed, view, initial, side, tuple((k, v[0]) for k, v in bills.items()))
    decision = Decision(case, 96, (screen, deep, final), count, draws, tuple(entries))
    run = PanelRun(decision, tuple(charges), tuple(panels), {k: k[0] for k in bills})
    assert all(t.value == bills[t.root][1] for t in charges[:screen])
    if routes >= 5:
        support = run.support()
        values = support.values
        winner = min(support.eligible, key=lambda k: (-bills[k][-1], -bills[k][1], k))
        assert decision.winner.key == winner
    else:
        assert not panels and all(t.shared_from is None for t in charges)
        values = defaultdict(list)
        for t in charges:
            if t.complete and t.stage == (0 if routes == 1 else 2):
                values[t.root].append(t.value)
    for key, (fee, _, mean, tail, score) in bills.items():
        assert integer_risk(values[key]) == (mean, tail)
        assert Objective(Fraction(1, 4), -fee).apply(mean, tail)[1] == score
    return (name, seed), arm, (run, book)


def account(arm, output):
    run, book = arm
    origin = run.decision.case[5]
    load, carrier = run.decision.winner.key
    fee, initial, current = book[load][carrier]
    actions, final = output[:-2], output[-2:]
    assert len(actions) == 15
    bills = Counter({origin: initial})
    for n, (kind, t, side, job, nodes, bill, before, after) in enumerate(actions, 1):
        assert kind == "A" and t == n and side == (origin ^ (t % 2))
        assert before == current and before != after and 1 <= nodes <= 96
        assert job >= 0 and bill >= 0
        current = after
        bills[side] += bill
    net = []
    for i, (kind, side, sent, served, late, beaten, paid, revenue, cash, signed, *rng) in enumerate(final):
        assert kind == "F" and side == origin ^ i and len(rng) == 2
        assert sent == served + late + beaten and paid == bills[side]
        assert signed == (0 if i else fee) and cash == 43 + 7 * 6 + revenue - paid
        net.append(revenue - paid - signed)
    assert final[0][-2:] == final[1][-2:]
    return net, rng


def verify(output):
    pairs, paths = defaultdict(dict), defaultdict(list)
    header, rows = None, []
    for line in output.splitlines() + ["end"]:
        kind, *fields = line.split()
        if kind in ("D", "end"):
            if header is not None:
                case, arm, decoded = decode(header, rows)
                assert arm not in pairs[case]
                pairs[case][arm] = decoded
            header, rows = fields, []
        elif kind in ("A", "F"):
            name, seed, arm, *values = fields
            paths[(name, int(seed)), int(arm)].append((kind, *map(int, values)))
        else:
            assert header is not None
            rows.append((kind, *map(int, fields)))
    population = {(name, seed) for name in ("canal", "ridge", "hub", "delta") for seed in range(6100, 6132)}
    assert pairs.keys() == population
    totals = Counter()
    for case, arms in pairs.items():
        (control, book), (shared, other) = arms[0], arms[1]
        assert book == other
        if len(book) < 5:
            assert control == shared
            print("tree control", case, control.decision.spent, control.decision.winner.key)
            continue
        result = compare_reuse(control, shared)
        assert result.preserved, (case, result)
        a, b = result.rounds
        totals.update(cases=1, legal=len(shared.decision.entries), rejected=len(book) - 1,
                      before=result.spent[0], after=result.spent[1], saved=result.saved,
                      shared=sum(t.shared_from is not None for t in shared.charges),
                      rounds_before=a, rounds_after=b, deeper=b > a,
                      discarded_before=result.excluded[0], discarded_after=result.excluded[1],
                      changed=result.changed_choice)
        totals[f"carrier_{shared.decision.winner.key[1]}"] += 1
        if result.changed_choice:
            (u, r), (v, s) = (account(arms[i], paths.pop((case, i))) for i in range(2))
            assert r == s and b > a
            print("settled", case, control.decision.winner.key, a, u, shared.decision.winner.key, b, v)
    assert not paths
    assert min(totals[k] for k in ("legal", "rejected", "deeper", "saved", "shared", "carrier_0", "carrier_1")) > 0
    print("contract pairs", dict(sorted(totals.items())))
    return totals


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("checks require normal Python")
    verify(subprocess.check_output(sys.argv[1:], text=True, timeout=120))
