"""Known counterexamples, direct residual checks and held-group isolation."""
from dataclasses import replace
from pathlib import Path
import math
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from strategy_lab import partial_pooling as pp  # noqa: E402


def samples(first, last, shift):
    for group in range(first, last):
        for j in range(12):
            x, member = float((j + group) % 4 < 2) * 2 - 1, j >= 10
            y = .5 + .16 * x + member * shift * x
            yield pp.Observation(group, j, (x, 1.), member, y)


class Models(unittest.TestCase):
    def test_known_members(self):
        def errors(shift):
            fits = pp.fit(samples(0, 4, shift), samples(4, 7, shift))
            held = list(samples(7, 10, shift))
            self.assertEqual(tuple(fits), pp.MODES)
            result = {}
            for kind, candidate in fits.items():
                self.assertEqual(len(candidate.validation), 6)
                self.assertEqual(candidate.penalty, min(candidate.validation, key=lambda p: p[1])[0])
                pred = candidate.holdout(held)
                result[kind] = sum((r.outcome - p) ** 2 for r, p in zip(held, pred) if r.member)
            return result

        shared, opposed = errors(0.), errors(-.32)
        self.assertLess(shared["pooled"], shared["independent"])
        self.assertLess(opposed["independent"], opposed["pooled"])
        self.assertLess(opposed["partial"], opposed["pooled"])

    def test_direct_normal_equations(self):
        # The right-hand side sums each outcome once. Check the full regularized
        # residual gradient without reconstructing any training sufficient statistic.
        train = list(samples(0, 5, .2))
        fits = pp.fit(train, samples(5, 8, .2), grid=(.7,))
        for mode, f in fits.items():
            residual = [[0.] * 3 for _ in range(2)]
            for c in train:
                z = [1.] + [(x - m) / s for x, m, s in zip(c.features, f.mean, f.scale)]
                e = sum(a * b for a, b in zip(z, f.weights[c.member])) - c.outcome
                for j, z_j in enumerate(z):
                    residual[c.member][j] += e * z_j
            for j, (g0, g1) in enumerate(zip(*residual)):
                a, b = f.weights[0][j], f.weights[1][j]
                penalty = f.penalty if j else 1e-6
                if mode == "independent":
                    self.assertAlmostEqual(g0 + penalty * a, 0.)
                    self.assertAlmostEqual(g1 + penalty * b, 0.)
                else:
                    self.assertAlmostEqual(g0 + g1 + penalty * a, 0.)
                    if mode == "pooled":
                        self.assertEqual(a, b)
                    else:
                        self.assertAlmostEqual(g1 + f.penalty * (b - a), 0.)

    def test_isolation(self):
        tr, va, te = [list(samples(i, i + 2, .1)) for i in (0, 2, 4)]
        fits = pp.fit(tr, va)
        missing = replace(tr[0], key=100, features=(1e6, 4.), outcome=None)
        self.assertEqual(fits, pp.fit(tr + [missing], va))
        self.assertEqual(fits, pp.fit(tr, [r if r.member else replace(r, outcome=0.) for r in va]))
        for fit in fits.values():
            self.assertEqual(fit.holdout(te), fit.holdout([replace(r, outcome=None) for r in te]))
            self.assertRaises(ValueError, fit.holdout, te + va[:1])
            self.assertRaises(ValueError, fit.holdout, te + tr[:1])
            self.assertRaises(ValueError, fit.predict, (math.nan, 0.), False)
            self.assertRaises(ValueError, fit.predict, (1.,), True)
        self.assertRaises(ValueError, pp.fit, tr + tr[:1], va)
        self.assertRaises(ValueError, pp.fit, tr, va + [missing])
        self.assertRaises(ValueError, pp.fit, tr, [r for r in va if not r.member])
        self.assertRaises(ValueError, pp.fit, [r for r in tr if r.member], va)
        self.assertRaises(ValueError, pp.fit, tr, va, (1., 1.))
        self.assertRaises(ValueError, pp.fit, tr, va, (0.,))
        self.assertRaises(ValueError, replace, tr[0], outcome=-1)
        self.assertRaises(ValueError, replace, tr[0], outcome=math.nan)
        self.assertRaises(ValueError, replace, tr[0], member=1)


if __name__ == "__main__":
    unittest.main()
