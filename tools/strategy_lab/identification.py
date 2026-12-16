"""What can *observable* signal laws tell us about a decision?

A probe gives signal probabilities under each type (one row per type)
and the EXACT observable distribution under one intervention. Several
probes can be combined only for a common type mixture. Empirical counts
do not supply such equalities. Missing responses impose no equation.
The contrast is the expected difference between two fixed executable
policies by type. Do not optimize a new policy inside each hidden type.
For nonlinear risk use return laws, not risk computed separately by type.
"""
from dataclasses import dataclass
from fractions import Fraction as Q
from itertools import combinations


def _number(x):
    if type(x) not in (int, Q):
        raise ValueError("use exact numbers")
    return Q(x)


def _prob(row):
    row = tuple(map(_number, row))
    if sum(row) != 1 or min(row) < 0:
        raise ValueError("probability law")
    return row


def _reduce(rows, n):
    rows = [list(row) for row in rows]
    rank = 0
    for j in range(n):
        pivot = next((i for i in range(rank, len(rows)) if rows[i][j]), None)
        if pivot is None:
            continue
        rows[rank], rows[pivot] = rows[pivot], rows[rank]
        raw = rows[rank]
        base = rows[rank] = [x / raw[j] for x in raw]
        for i, row in enumerate(rows):
            if i != rank and row[j]:
                rows[i] = [x-row[j]*y for x, y in zip(row, base)]
        rank += 1
    if any(row[-1] for row in rows[rank:]):
        return None
    return rows[:rank]


@dataclass(frozen=True)
class Range:
    closed: bool
    bases: int
    low: Q | None
    high: Q | None
    smallest: tuple
    largest: tuple

    @property
    def status(self):
        if not self.closed:
            return "unresolved"
        if not self.smallest:
            return "incompatible"
        if self.low == self.high:
            return "identified"
        if self.low > 0 or self.high < 0:
            return "strict preference"
        return "ambiguous"


def contrast(delta, probes, *, budget):
    """Exact simplex section by basic feasible solutions, small models.

    The closed endpoints are sharp. An interrupted enumeration gives
    conservative outer bounds and the best witnesses seen, if any.
    """
    delta = tuple(map(_number, delta))
    n = len(delta)
    if not n or type(budget) is not int or budget < 0:
        raise ValueError("empty contrast or invalid budget")
    rows = [(Q(1),)*(n+1)]
    for table, observation in probes:
        p = _prob(observation)
        table = tuple(map(_prob, table))
        if len(table) != n or any(len(row) != len(p) for row in table):
            raise ValueError("probe shape")
        rows.extend(zip(*table, p))
    rows = _reduce(rows, n)
    if rows is None:
        return Range(True, 0, None, None, (), ())
    rank = len(rows)
    low = high = None
    left = right = ()
    paid = 0
    for subset in combinations(range(n), rank):
        if paid == budget:
            return Range(False, paid, min(delta), max(delta), left, right)
        paid += 1
        square = _reduce(([row[j] for j in subset]+[row[-1]] for row in rows), rank)
        if not square or len(square) < rank or min(row[-1] for row in square) < 0:
            continue
        mass = [Q(0)]*n
        for j, row in zip(subset, square):
            mass[j] = row[-1]
        value = sum(x*y for x, y in zip(delta, mass))
        if low is None or value < low:
            low, left = value, tuple(mass)
        if high is None or value > high:
            high, right = value, tuple(mass)
    return Range(True, paid, low, high, left, right)


def return_band(law, low, high, *, epsilon, alpha, weight):
    """Sharp interval under a Kolmogorov distance on the terminal payoff.

    A TV bound on that law also suffices. The declared range has to hold
    for both laws and the radius has to hold for the evaluated intervention.
    Neither follows from a small historical loss on other signals.
    """
    low, high, epsilon, alpha, weight = map(_number, (low, high, epsilon, alpha, weight))
    if not (low <= high and 0 <= epsilon <= 1 and 0 < alpha <= 1 and 0 <= weight <= 1):
        raise ValueError("range or risk")
    pmf = {low: Q(0), high: Q(0)}
    for price, probability in law:
        x, p = _number(price), _number(probability)
        if x < low or x > high or p < 0:
            raise ValueError("payoff or mass")
        pmf[x] = pmf.get(x, Q(0)) + p
    _prob(pmf.values())

    def penalty(cdf):
        return (1-weight)*cdf + weight*min(1, cdf/alpha)

    support = sorted(pmf)
    lower = upper = high
    cdf = Q(0)
    for x, y in zip(support, support[1:]):
        cdf += pmf[x]
        lower -= (y-x)*penalty(min(1, cdf+epsilon))
        upper -= (y-x)*penalty(max(0, cdf-epsilon))
    return lower, upper
