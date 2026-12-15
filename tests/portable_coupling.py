"""Independent small-table checks for the perfect-information comparator."""
from fractions import Fraction as F
from itertools import permutations, product
from pathlib import Path
from random import Random
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab.coupling import oracle_gap, oracle_range


def direct(v, weight):
    n = len(v)
    mean = F(sum(v), n)
    tail = F(sum(sorted(v * 4)[:n]), n)
    mixture = (1 - weight) * int(mean) + weight * int(tail)
    q, r = divmod(abs(mixture.numerator), mixture.denominator)
    return (1 - weight) * mean + weight * tail, (-1 if mixture < 0 else 1) * (q + (2 * r >= mixture.denominator))


def difference(kept, more, weight):
    full = direct(list(map(max, zip(*kept, *more))), weight)
    restricted = direct(list(map(max, zip(*kept))), weight)
    return tuple(x - y for x, y in zip(full, restricted))


def truth(columns, split, weight):
    # Simultaneously relabeling all rows fixes column zero without loss.
    cases = []
    for rest in product(*(set(permutations(col)) for col in columns[1:])):
        x = (columns[0], *rest)
        cases.append(difference(x[:split], x[split:], weight))
    continuous, integer = zip(*cases)
    return min(continuous), max(continuous), min(integer), max(integer)


class Coupling(unittest.TestCase):
    def witnesses(self, kept, extra, weight, result):
        for x in (result.minimum, result.maximum, result.integer_min.witness, result.integer_max.witness):
            for src, dst in ((kept, x.kept), (extra, x.withdrawn)):
                self.assertEqual(list(map(sorted, src)), list(map(sorted, dst)))
            self.assertEqual((x.loss.continuous, x.loss.integer), difference(x.kept, x.withdrawn, weight))

    def test_rank_is_shared(self):
        # Ignoring the common ordering would allow a spurious gain of one half.
        r = oracle_range([[0, 1], [0, 1]], [[0, 0]], 0)
        self.assertEqual((r.minimum.loss.continuous, r.maximum.loss.continuous), (0, 0))
        self.assertEqual((r.integer_min.outer, r.integer_max.outer), (0, 0))

    def test_neither_extreme_of_retained_is_best(self):
        x, y, w = [[0, 0, 5, 10]] * 2, [[0, 0, 0, 20]], F(1, 2)
        r = oracle_range(x, y, w)
        self.witnesses(x, y, w, r)
        self.assertEqual((r.minimum.loss.continuous, r.maximum.loss.continuous), (F(5, 4), 5))
        self.assertEqual(sorted(map(max, zip(*r.maximum.kept))), [0, 5, 10, 10])

    def test_minimum_loss_is_not_preserved_by_truncation(self):
        x, y = [[-3, 0, 1]] * 2, [[-10, -10, 5]]
        r = oracle_range(x, y, 0)
        self.witnesses(x, y, 0, r)
        self.assertEqual((r.minimum.loss.integer, r.integer_min.outer), (2, 0))
        self.assertTrue(r.integer_min.exact)

    def test_opposite_ties(self):
        x = [[-10, 0, 12, 18], [-10, 0, 18, 18]]
        y = [[-20, -20, -20, -2]]
        w = F(1, 2)
        for cap in (0, 1):
            r = oracle_range(x, y, w, transition_limit=cap)
            self.assertEqual(r.integer_max.transitions, cap)
            self.assertFalse(r.integer_max.exact)
            self.assertEqual((r.integer_max.witness.loss.integer, r.integer_max.outer), (5, 6))
        r = oracle_range(x, y, w)
        self.witnesses(x, y, w, r)
        self.assertTrue(r.integer_max.exact)
        self.assertEqual((r.maximum.loss.integer, r.integer_max.outer), (5, 6))

    def test_last_gap_and_component_signs(self):
        # Omitting the gap between a paid prefix and its continuation
        # loses the only growing integer case here.
        x, y = [[-1, -1, 2, 3], [-1, -1, 3, 3]], [[-2, -1, -1, 2]]
        r = oracle_range(x, y, 0)
        self.assertTrue(r.integer_max.exact)
        self.assertEqual((r.maximum.loss.continuous, r.integer_max.outer), (F(3, 4), 1))
        x, y = [[-1, 0, 1], [-2, -1, 0]], [[-2, 1, 2]]
        r = oracle_range(x, y, 0)
        self.assertEqual((r.minimum.loss.integer, r.integer_min.outer), (1, 0))
        # Both continuous scores are positive while their tails straddle zero.
        for a, b, diff, score in (([-1, 0, 5, 5, 6], [0, 4, 6, 7, 7], F(17, 10), 0),
                                  ([-4, 1, 5, 6, 6], [-4, 2, 2, 2, 2], F(1, 5), 2)):
            loss = oracle_gap([a], [b], F(1, 2))
            self.assertEqual((loss.continuous, loss.integer), (diff, score))

    def test_known_alignment_and_blind_commitment(self):
        # An all-knowing agent can gain from a withdrawn option in some
        # rows, while neither deterministic advance choice beats the other.
        keep, more = [[0, 10]], [[10, 0]]
        self.assertEqual(oracle_gap(keep, more, 0).integer, 5)
        self.assertEqual(oracle_gap(keep, [more[0][::-1]], 0).integer, 0)
        self.assertEqual(direct(keep[0], 0), direct(more[0], 0))
        self.assertEqual(oracle_range(keep, more, 0, transition_limit=0).integer_max.outer, 5)

    def test_every_ordering(self):
        rng = Random(601)
        for j in range(96):
            size = j % 4 + 1
            count = rng.randint(2, 3 if size == 4 else 4)
            split = rng.randrange(1, count)
            w = rng.choice((0, 1, F(1, 4), F(1, 2), F(3, 5), F(43, 101)))
            cols = [tuple(rng.randrange(-10, 11) for _ in range(size)) for _ in range(count)]
            kept, extra = cols[:split], cols[split:]
            a, b, c, d = truth(cols, split, w)
            r = oracle_range(kept, extra, w)
            self.witnesses(kept, extra, w, r)
            self.assertTrue(r.integer_min.exact and r.integer_max.exact)
            self.assertEqual((r.minimum.loss.continuous, r.maximum.loss.continuous,
                              r.integer_min.outer, r.integer_max.outer), (a, b, c, d))
            partial = oracle_range(kept, extra, w, transition_limit=j % 5)
            self.assertTrue(partial.integer_min.outer <= c <= partial.integer_min.witness.loss.integer)
            self.assertTrue(partial.integer_max.witness.loss.integer <= d <= partial.integer_max.outer)
            self.witnesses(kept, extra, w, partial)

    def test_unbounded_signed_units(self):
        big = 10 ** 44
        x, y = [[-big], [big]], [[3 * big]]
        r = oracle_range(x, y, F(1, 7))
        self.assertEqual((r.integer_min.outer, r.integer_max.outer), (2 * big, 2 * big))

    def test_missing_observations_or_invalid_weights(self):
        for kept, extra, w in (([], [[0]], 0), ([[1]], [], 0), ([[]], [[]], 1), ([[0]], [[True]], 0),
                               ([[1, 2]], [[1]], 1), ([[None]], [[2]], 0), ([[0]], [[1]], F(-1)),
                               ([[1]], [[1]], 2), ([[0]], [[1]], 0.5)):
            for fn in oracle_range, oracle_gap:
                self.assertRaises(ValueError, fn, kept, extra, w)
        for cap in (-1, False, 2.5):
            self.assertRaises(ValueError, oracle_range, [[0]], [[1]], 0, transition_limit=cap)


if __name__ == "__main__":
    unittest.main()
