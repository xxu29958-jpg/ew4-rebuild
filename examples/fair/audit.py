"""Exhaust the strategy space on paid rows. Play only the two selected plans."""
import argparse
from collections import Counter
from fractions import Fraction as Q
from itertools import product
import json
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from market import Day, Fair, Market, Offer, reserve  # noqa: E402
from planner import UNIT, Policy, decide, project  # noqa: E402
from sample import load_days, play  # noqa: E402
from strategy_lab.continuation import Estimate, Objective, conditional_values  # noqa: E402
from strategy_lab.prices import Exposure, PriceCurve  # noqa: E402
from strategy_lab.recourse import score_policies  # noqa: E402

RISK = Objective(Q(1, 4))
SIGNALS = tuple(product((False, True), (0, 1)))


def check(ok, why):
    if not ok:
        raise ValueError(why)


def rejects(f, *args):
    try:
        f(*args)
    except ValueError:
        return
    raise AssertionError("accepted invalid operation")


def guards():
    fallback = Day(1, (4, 4), (0, 0), (6, 1))
    open_day = Day(0, (1, 1), (2, 1), (0, 9))
    worst = Market("all refuse", 10, (2, 2), (fallback,) * 6)
    # Both outside options are at least as good as a fee of four here.
    check(project(worst).nodes == 95, "lost tight budget witness")
    rejects(project, worst, 94)
    rejects(project, worst, 97)
    rejects(reserve, Market("cash", 4, (1, 2), worst.prior), Offer(1, 4))
    market = Market("escrow", 6, (2, 3), (open_day, fallback) * 3)
    offer = Offer(1, 4)
    first, twin = Fair(market, 0), Fair(market, 0)
    held = first.invite(offer)
    check(held.accepted and held.free == 1, "missing debit")
    rejects(first.invite, offer)
    rejects(first.deploy, twin.invite(offer), 0)
    rejects(first.deploy, held, 1)
    rejects(first.deploy, held, 2)
    actual = first.deploy(held, 0)
    check(actual.paid == 4 and actual.treasury == 1 and actual.payoffs == (3, 1), "guarantee")
    rejects(first.deploy, held, 0)
    second = Fair(market, 1, disclose=False)
    released = second.invite(offer)
    check(not released.accepted and released.free == 5 and released.bulletin is None, "release")
    check(second.deploy(released, 1).treasury == 9, "crew after rejection")
    # Hidden sales vary within the same answer. Neither arm may select by atom.
    x, y = (Day(0, (7, 8), (0, 0), s) for s in ((12, 0), (0, 12)))
    market = Market("alias", 2, (1, 1), (x, y) * 3)
    table = project(market)
    blind, full = (decide(table, state) for state in (False, True))
    check(blind.score == full.score == Q(7, 2) and len(full.best) == 2, "private information leak")
    rejects(blind.first.respond, Fair(market, 0).invite(Offer(0, 0)))


def expand(offer, study):
    """Expand on public messages. The restricted view must agree at both bulletins."""
    totals = {(p.world, p.action): p.total for p in study.outcomes}
    labels = tuple(s for s, _ in study.menus)
    for choices in product(*(menu for _, menu in study.menus)):
        by_signal = dict(zip(labels, choices, strict=True))
        reply = {s[0]: a for s, a in by_signal.items()}
        compatible = all(reply[s[0]] == a for s, a in by_signal.items())
        path = (offer.stall, offer.fee, *(by_signal.get(s, -1) for s in SIGNALS))
        net = tuple(totals[o.world, by_signal[o.signal]] for o in study.observations)
        score = Estimate.evaluate(study.scope, RISK, enumerate(net))
        a, b, *_ = sorted(net)
        check(score.score == score.raw == Q(3 * sum(net) + 4*a + 2*b, UNIT), "tail arithmetic")
        yield path, score, compatible, choices


def nested(estimate, study, disclose):
    """Diagnostic ablation. Re-start the bottom quarter within every message."""
    groups = {}
    for o in study.observations:
        key = o.signal if disclose else o.signal[0]
        groups.setdefault(key, []).append(estimate.values[o.world])
    value = 0
    for group in groups.values():
        tail = sum(max(0, min(4, len(group) - 4*i)) * n for i, n in enumerate(sorted(group)))
        value += 3*sum(group) + tail
    return Q(value, 4 * len(study.observations))


def local_best(plans, study, disclose):
    """Break ties benevolently at the root. Rejection here means every local optimum loses."""
    allowed = [(nested(score, study, disclose), score.score)
               for _, score, compatible, _ in plans if disclose or compatible]
    return max(allowed)[1]


def manual_payoff(market, day, notice, result):
    invited = notice.offer.stall
    booked = invited if notice.accepted else 0
    for i in (1, 2):
        outside = day.outside[i-1]
        gain = notice.offer.fee - day.effort[i-1]
        check((i == booked) == (i == invited and gain > outside), "vendor choice")
        check(result.payoffs[i-1] == (gain if i == booked else outside), "private payoff")
        check(result.receipts[i-1] == (day.sales[i-1] if i in (result.crew, booked) else 0), "sales")
    check(result.crew == 0 or result.crew != booked, "double booking")
    check(result.paid == (notice.offer.fee if booked else 0), "vendor payment")
    check(result.staffing == (market.wages[result.crew-1] if result.crew else 0), "wages")
    balance = market.treasury - bool(invited) - result.paid - result.staffing
    check(balance >= 0 and result.treasury == balance + sum(result.receipts), "cash conservation")


def inspect(market, stats):
    table = project(market)
    stats["profiles"] += 1
    stats["transitions"] += table.nodes
    stats["maximum"] = max(stats["maximum"], table.nodes)
    rows, lookup, blind = [], {}, set()
    wire = []
    local = {False: [], True: []}
    for offer, study in table.offers:
        plans = list(expand(offer, study))
        for public, scores in local.items():
            scores.append(local_best(plans, study, public))
        check_by_slot = score_policies(study, ((row[3], RISK) for row in plans))
        best = max(row[1].score for row in plans)
        check(best == check_by_slot.score and check_by_slot.witnesses ==
              tuple(p[3] for p in plans if p[1].score == best), "complete policy scores")
        for path, score, compatible, choices in plans:
            slot = len(rows)
            rows.append((slot, path, score))
            wire.append(" ".join(map(str, (*path, *score.values))))
            lookup[True, Policy(offer, tuple((s, a) for (s, _), a in zip(study.menus, choices, strict=True)))] = slot
            if compatible:
                masked = {(s[0], None): a for (s, _), a in zip(study.menus, choices, strict=True)}
                lookup[False, Policy(offer, tuple(masked.items()))] = slot
                blind.add(slot)
    stats["policies"] += len(rows)
    stats["reply_only"] += len(blind)
    before = conditional_values(row for row in rows if row[0] in blind)
    after = conditional_values(rows)
    prefixes = [k for k in after if len(k) < 6]
    covered = sum(k in before for k in prefixes)
    expected = [covered, len(prefixes)-covered]
    stats["parent_updates"] += covered
    stats["new_prefixes"] += len(prefixes)-covered
    decisions = []
    for disclose, levels in ((False, before), (True, after)):
        choice = decide(table, disclose)
        stats["thresholds"] += choice.probes
        gap = levels[()].score - max(local[disclose])
        check(gap >= 0, "incoherent information sets")
        stats["local_losses_" + ("bulletin" if disclose else "reply")] += gap > 0
        winners = levels[()].witnesses
        check(tuple(lookup[disclose, p] for p in choice.best) == winners and
              choice.score * UNIT == levels[()].score, "shared threshold optimum or ties")
        expected.extend((levels[()].score, len(winners), *winners))
        evidence = rows[winners[0]][2]
        decisions.append((choice, evidence))
        exposure = []
        for world, day in enumerate(market.prior):
            notice, result = play(market, world, choice.first, disclose)
            manual_payoff(market, day, notice, result)
            check(result.gain(market) * UNIT == evidence.values[world], "projection and settlement differ")
            stats["plays"] += 1
            stats["invites"] += bool(notice.offer.stall)
            stats["accepted"] += notice.accepted
            stats["fallback"] += bool(notice.offer.stall and not notice.accepted and result.crew)
            stats["joint"] += bool(notice.accepted and result.crew)
            stats["wait"] += not notice.accepted and not result.crew
            exposure.append(Exposure(world, 1, result.gain(market), notice.accepted))
        # An ex-post utility cost only on acceptance. It cannot change the bid or feasibility.
        curve = PriceCurve(evidence.panel, exposure)
        check(curve.at(0) == choice.score, "double debit")
        if disclose:
            threshold = curve.affordable(decisions[0][0].score)
            check(threshold is not None, "optional information hurt")
            if threshold.high is not None:
                check(curve.at(threshold.high) == decisions[0][0].score and
                      curve.at(threshold.high + 1) < decisions[0][0].score, "conditional price")
                stats["finite_prices"] += 1
    (prior, a), (updated, b) = decisions
    stats["strict_gain"] += updated.score > prior.score
    stats["changed_offer"] += updated.first.offer != prior.first.offer
    stats["worse_days"] += sum(x > y for x, y in zip(a.values, b.values, strict=True))
    stats["better_days"] += sum(x < y for x, y in zip(a.values, b.values, strict=True))
    return [str(len(rows)), *wire], " ".join(map(str, expected))


def audit(exe):
    guards()
    lines, results, counters = [], [], Counter()
    for name, days in load_days().items():
        for cash, wages in product(range(11), ((3, 4), (2, 2), (6, 1))):
            wire, expected = inspect(Market(name, cash, wages, days), counters)
            lines.extend(wire)
            results.append(expected)
    run = subprocess.run([exe], input="\n".join(lines)+"\n", capture_output=True, text=True,
                         check=True, timeout=30)
    check(run.stdout.splitlines() == results, "native prefix, score or tie mismatch")
    return dict(sorted(counters.items()))


def check_terms(exe):
    """Compare every legal payment, public strategy, best tie and value."""
    wire, expected = [], []
    counts = Counter()
    for name, days in load_days().items():
        for cash, wages in product(range(11), ((3, 4), (2, 2), (6, 1))):
            market = Market(name, cash, wages, days)
            direct, shared = project(market), project(market, reuse=True)
            check(shared.offers == direct.offers, "lost an offer, message or outcome")
            check(shared.nodes + shared.composed == direct.nodes <= 96, "ledger")
            rejects(lambda: project(market, shared.nodes - 1, reuse=True))
            counts["profiles"] += 1
            counts["direct"] += direct.nodes
            counts["fresh"] += shared.nodes
            counts["composed"] += shared.composed
            counts["max_fresh"] = max(counts["max_fresh"], shared.nodes)
            counts["fits_48_direct"] += direct.nodes <= 48
            counts["fits_48_shared"] += shared.nodes <= 48
            for disclose in (False, True):
                check(decide(direct, disclose) == decide(shared, disclose), "changed policy set")
            paid = {}
            for offer, study in direct.offers:
                counts["policies"] += sum(1 for _ in product(*(m for _, m in study.menus)))
                values = {(o.world, o.action): o.total // UNIT for o in study.outcomes}
                if not offer.stall:
                    paid = values
                    continue
                for (world, crew), net in values.items():
                    if crew:
                        wire.append(f"{values[world, 0]} {paid[world, 0]} {paid[world, crew]}")
                        expected.append(str(net))
    check(len(wire) == counts["composed"] > 0, "logical reads")
    check(counts["fits_48_direct"] < counts["fits_48_shared"], "no additional complete projections")
    proc = subprocess.run([exe, "--terms"], input="\n".join(wire)+"\n", capture_output=True,
                          text=True, check=True, timeout=20)
    check(proc.stdout.splitlines() == expected, "native terminal composition failed")
    return dict(sorted(counts.items()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checker", type=Path)
    parser.add_argument("--terms", action="store_true")
    args = parser.parse_args()
    print(json.dumps((check_terms if args.terms else audit)(args.checker.resolve()), sort_keys=True))
