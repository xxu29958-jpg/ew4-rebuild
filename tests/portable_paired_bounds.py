"""Independent checks on fixed panels. No game data or transition budget."""
from fractions import Fraction as F
from itertools import product
from pathlib import Path
from random import Random
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab.continuation import WorldSet
from strategy_lab.paired_bounds import PairBand, paired_bounds


def score(v, w):
    n = len(v)
    mean = F(sum(v), n)
    tail = F(sum(sorted(v * 4)[:n]), n)
    mixed = (1 - w) * int(mean) + w * int(tail)
    k, rem = divmod(abs(mixed.numerator), mixed.denominator)
    return (1 - w) * mean + w * tail, (-1 if mixed < 0 else 1) * (k + (rem * 2 >= mixed.denominator))


def difference(a, b, w, c):
    return tuple(x - y + c for x, y in zip(score(a, w), score(b, w)))


def panel(rows, w, c=0, limit=0):
    ids = tuple(range(len(rows)))
    job = WorldSet("case", "reader", "fixed", ids)
    return paired_bounds(job, reversed(tuple(zip(ids, rows))), w, adjustment=c, split_limit=limit)


def fixed(a, b):
    return PairBand(a, a, b, b, a - b, a - b)


def validate(x, rows, w, c):
    if not __debug__:
        raise RuntimeError("enable assertions")
    for sign, result in ((1, x.maximum), (-1, x.minimum)):
        for v in (result.relaxed, result.witness):
            for a, b, r in zip(v.a, v.b, rows, strict=True):
                assert r.a_low <= a <= r.a_high and r.b_low <= b <= r.b_high
                assert r.delta_low <= a - b <= r.delta_high
            assert (v.continuous, v.integer) == difference(v.a, v.b, w, c)
        # A dual lower bound for the second tail at each possible threshold
        # gives an upper proof. Check it without the solver's box reduction.
        faces = []
        for row in rows:
            r = row if sign == 1 else row.reverse()
            d = min(r.a_high - r.b_low, r.delta_high)
            faces.append((max(r.a_low, r.b_low + d), min(r.a_high, r.b_high + d), d))
        assert [t for t, _ in result.thresholds] == sorted({t for lo, hi, _ in faces for t in (lo, hi)})
        n = len(rows)
        for t, tau in result.thresholds:
            tail = n * (t - tau)
            for lo, hi, d in faces:
                tail -= 4 * max(t - hi, 0)
                tail += 4 * max(tau + d - min(max(t, lo), hi), 0)
            mean = sum(d for _, _, d in faces)
            cap = F((1 - w) * mean + w * tail, n)
            assert cap <= sign * (result.relaxed.continuous - c)
            av = sum(sorted(result.relaxed.a * 4)[:n])
            bv = sum(sorted(result.relaxed.b * 4)[:n])
            assert tail <= sign * (av - bv)
        assert sign * result.outer >= sign * result.witness.integer


class Paired(unittest.TestCase):
    def test_sign(self):
        rows = [fixed(-4, -9)] + [fixed(8, 4)] * 3
        x = panel(rows, F(1, 2), -5)
        self.assertEqual((x.minimum.outer, x.maximum.outer), (1, 1))
        self.assertEqual(x.maximum.relaxed.continuous, F(-3, 8))
        validate(x, rows, F(1, 2), -5)

    def test_fractional(self):
        rows = [fixed(1, 0)] + [fixed(1, 4)] * 4
        x = panel(rows, F(1))
        self.assertEqual((x.maximum.relaxed.continuous, x.maximum.outer), (F(1, 5), 1))
        rows = [PairBand(0, 10, -10, 0, 10, 10), fixed(10, -10)] + [fixed(5, 5)] * 3
        x = panel(rows, F(1))
        self.assertEqual(x.maximum.relaxed.a[0], 5)
        self.assertEqual(x.maximum.relaxed.continuous, 14)
        validate(x, rows, F(1), 0)

    def test_integer_optimum(self):
        rows = [PairBand(-4, -1, -1, 2, -3, -3)] + [fixed(1, 1)] * 3
        x = panel(rows, F(1, 2), limit=3)
        self.assertEqual(x.maximum.relaxed.integer, -2)
        self.assertEqual((x.maximum.witness.integer, x.maximum.outer), (-1, -1))

    def test_common_and_large(self):
        huge = 10**50
        rows = [PairBand(-huge, huge, -huge, huge, 0, 0)] * 96
        x = panel(rows, F(17, 43), 3)
        self.assertEqual((x.minimum.outer, x.maximum.outer), (3, 3))
        validate(x, rows, F(17, 43), 3)
        rows[-1] = PairBand(-huge, huge, -huge, huge, -1, 1)
        x = panel(rows, F(0))
        self.assertEqual((x.minimum.outer, x.maximum.outer), (-1, 1))
        self.assertEqual(x.minimum.gap + x.maximum.gap, 0)

    def test_rounding_and_grid(self):
        x = panel([fixed(0, -1), fixed(0, 0)], F(1, 2))
        self.assertEqual(x.maximum.outer, 1)  # One side rounds down by half.
        x = panel([PairBand(3, 5, 0, 2, 3, 3), fixed(0, 0)], F(0))
        self.assertEqual((x.maximum.outer, x.maximum.witness.b[0]), (2, 1))
        x = panel([PairBand(-2, -1, 0, 1, -2, -2), PairBand(0, 1, 1, 2, -1, -1)] + [fixed(10, 10)] * 4, F(1))
        self.assertEqual((x.maximum.outer, x.maximum.gap), (-1, 0))

    def test_residual_carry(self):
        from strategy_lab.paired_bounds import _fixed_tail_sum
        rng = Random(212591)
        for i in range(512):
            n = rng.randint(1, 96)
            q = rng.randint(1, 10**24 if i % 3 == 0 else 71)
            w = F(rng.randint(0, q), q)
            start = rng.randint(-80, 40)
            end = start + rng.randint(0, 70)
            shift = rng.randint(-90, 90)
            u, v = rng.randint(-100, 100), rng.randint(-100, 100)

            def mixed(s, tail):
                raw = (1 - w) * int(F(s, n)) + w * tail
                return int(raw + F(1 if raw >= 0 else -1, 2))

            def value(s):
                return mixed(s + shift, u) - mixed(s, v)

            spot = _fixed_tail_sum(start, end, shift, n, u, v, w)
            self.assertTrue(start <= spot <= end)
            self.assertEqual(value(spot), max(map(value, range(start, end+1))))

    def test_joint_signs(self):
        low, high = (-5, -2, -1, 3, 1, -3), (-4, -1, 1, 4, 3, -2)
        delta = (-3, -4, 1, 1, -2, -5)
        rows = [PairBand(p+d, q+d, p, q, d, d) for p, q, d in zip(low, high, delta)]
        quick = panel(rows, F(1, 4))
        tight = panel(rows, F(1, 4), limit=1)
        self.assertEqual((quick.maximum.outer, tight.maximum.outer, tight.maximum.splits), (-1, -2, 0))

    def test_invalid(self):
        for args in ((1, 0, 2, 3, -2, 2), (1, 1, 1, 1, 1, 2), (0, 2, 0, 2, 1, -1),
                     (0.0, 0, 0, 0, 0, 0), (0, 0, 0, 0, False, 0)):
            self.assertRaises(ValueError, PairBand, *args)
        for w in (-1, 0.5, True, 2):
            self.assertRaises(ValueError, panel, [fixed(1, 0)], w)
        for limit in (-1, True):
            self.assertRaises(ValueError, panel, [fixed(1, 0)], 0, 0, limit)
        p = WorldSet(1, 2, 3, ("x", "y"))
        cols = [("x", fixed(0, 0)), ("y", fixed(4, 5))]
        for bad in (cols[:1], cols * 2, cols[1:] * 2, cols[:1] + [("other", fixed(4, 5))],
                    cols[:1] + [("y", None)]):
            self.assertRaises(ValueError, paired_bounds, p, bad, 0)

    def test_product(self):
        rng = Random(2763)
        for i in range(96):
            w, c = F(rng.randint(0, 4), 4), rng.randint(-2, 2)
            rows, choices = [], []
            for _ in range(i % 5 + 1):
                a, b = rng.randint(-8, 8), rng.randint(-8, 8)
                row = PairBand(a, a + rng.randrange(3), b, b + rng.randrange(3),
                               a - b - rng.randrange(2), a - b + rng.randrange(2))
                rows.append(row)
                choices.append([(x, y) for x in range(a, row.a_high + 1) for y in range(b, row.b_high + 1)
                                if row.delta_low <= x - y <= row.delta_high])
            values = [difference(*zip(*points), w, c) for points in product(*choices)]
            first, last = panel(rows, w, c), panel(rows, w, c, limit=256)
            raw, integers = zip(*values)
            self.assertEqual((last.minimum.relaxed.continuous, last.maximum.relaxed.continuous),
                             (min(raw), max(raw)))
            self.assertEqual((last.minimum.outer, last.maximum.outer), (min(integers), max(integers)))
            self.assertEqual(last.minimum.gap + last.maximum.gap, 0)
            self.assertLessEqual(first.minimum.outer, min(integers))
            self.assertGreaterEqual(first.maximum.outer, max(integers))
            validate(first, rows, w, c)
            validate(last, rows, w, c)


if __name__ == "__main__":
    unittest.main()
