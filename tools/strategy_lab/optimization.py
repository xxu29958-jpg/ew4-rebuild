"""Bounded full-covariance optimization and weighted interval targets."""
from __future__ import annotations
import math
import random
from typing import Callable, List, Optional, Sequence, Tuple


def banded_hinge(val: float, band: Sequence[float]) -> float:
    lo, hi = float(band[0]), float(band[1])
    if val < lo:
        return lo - val
    if val > hi:
        return val - hi
    return 0.0


def interval_loss(observations, weights):
    """Sum squared distances to target bands in caller-specified component order.

    observations holds (component key, reported scope, measured value, [low, high]).
    Missing data is an adapter decision. Never silently count a non-finite measurement as zero.
    """
    components = {key: 0.0 for key in weights}
    violations = []
    for component, scope, value, band in observations:
        if len(band) != 2 or not all(math.isfinite(float(v)) for v in (*band, value)) or band[0] > band[1]:
            raise ValueError("invalid measurement or band")
        h = banded_hinge(float(value), band)
        if h > 0.0:
            violations.append({"scope": scope, "value": value, "band": list(band), "hinge": h})
        components[component] += h * h
    loss = 0.0
    for key, w in weights.items():
        if not math.isfinite(float(w)) or float(w) < 0:
            raise ValueError("invalid target weight")
        loss += float(w) * components[key]
    return {"total_loss": loss, "components": components,
            "violation_count": len(violations), "violations": violations}


def probability_targets(probabilities, cap, floor, component="alpha_rank"):
    """Dominance and low-probability checks for a stationary distribution."""
    if probabilities:
        yield component, "alpha_rank:dominance_cap", max(probabilities), [0.0, cap]
        for i, value in enumerate(probabilities):
            yield component, f"alpha_rank:zero_trap[{i}]", value, [floor, 1.0]


def jacobi_eigh(mat: Sequence[Sequence[float]], max_sweeps: int = 80, tol: float = 1e-12) -> Tuple[List[float], List[List[float]]]:
    """Exact pure-Python Jacobi symmetric eigendecomposition: A = V diag(d) V^T."""
    n = len(mat)
    A = [list(row) for row in mat]
    V = [[1.0 if i == j else 0.0 for j in range(n)] for i in range(n)]
    for _ in range(max_sweeps):
        max_off = 0.0
        p, q = 0, 1
        for i in range(n):
            for j in range(i + 1, n):
                v = abs(A[i][j])
                if v > max_off:
                    max_off = v
                    p, q = i, j
        if max_off < tol:
            break
        diff = A[q][q] - A[p][p]
        if abs(A[p][q]) < abs(diff) * 1e-36:
            t = A[p][q] / diff
        else:
            phi = diff / (2.0 * A[p][q])
            t = 1.0 / (abs(phi) + math.sqrt(phi * phi + 1.0))
            if phi < 0.0:
                t = -t
        c = 1.0 / math.sqrt(1.0 + t * t)
        s = t * c
        tau = s / (1.0 + c)
        h = t * A[p][q]
        A[p][p] -= h
        A[q][q] += h
        A[p][q] = 0.0
        A[q][p] = 0.0
        for r in range(n):
            if r == p or r == q:
                continue
            arp, arq = A[r][p], A[r][q]
            A[r][p] = A[p][r] = arp - s * (arq + tau * arp)
            A[r][q] = A[q][r] = arq + s * (arp - tau * arq)
        for r in range(n):
            vrp, vrq = V[r][p], V[r][q]
            V[r][p] = vrp - s * (vrq + tau * vrp)
            V[r][q] = vrq + s * (vrp - tau * vrq)
    return [A[i][i] for i in range(n)], V


class SimpleCMAES:
    """Lightweight bounded full-covariance CMA-ES (Hansen 2016) in pure Python."""

    def __init__(
        self,
        mean: Sequence[float],
        sigma: float,
        bounds: Sequence[Tuple[float, float]],
        popsize: Optional[int] = None,
        seed: int = 1805,
    ) -> None:
        self.dim = len(mean)
        self.mean = [float(x) for x in mean]
        self.sigma = float(sigma)
        self.bounds = [(float(lo), float(hi)) for lo, hi in bounds]
        self.rng = random.Random(seed)
        self.lam = popsize if popsize is not None else (4 + int(3 * math.log(max(2, self.dim))))
        self.mu = max(1, self.lam // 2)

        raw_w = [math.log(self.mu + 0.5) - math.log(i + 1) for i in range(self.mu)]
        s_w = sum(raw_w)
        self.weights = [w / s_w for w in raw_w]
        self.mu_eff = 1.0 / sum(w * w for w in self.weights)

        d = self.dim
        self.cc = (4.0 + self.mu_eff / d) / (d + 4.0 + 2.0 * self.mu_eff / d)
        self.cs = (self.mu_eff + 2.0) / (d + self.mu_eff + 5.0)
        self.c1 = 2.0 / ((d + 1.3) ** 2 + self.mu_eff)
        self.cmu = min(1.0 - self.c1, 2.0 * (self.mu_eff - 2.0 + 1.0 / self.mu_eff) / ((d + 2.0) ** 2 + self.mu_eff))
        self.damps = 1.0 + 2.0 * max(0.0, math.sqrt((self.mu_eff - 1.0) / (d + 1.0)) - 1.0) + self.cs
        self.chi_n = math.sqrt(d) * (1.0 - 1.0 / (4.0 * d) + 1.0 / (21.0 * d * d))

        self.pc = [0.0] * d
        self.ps = [0.0] * d
        self.C = [[1.0 if i == j else 0.0 for j in range(d)] for i in range(d)]
        self.B = [[1.0 if i == j else 0.0 for j in range(d)] for i in range(d)]
        self.D = [1.0] * d
        self.gen = 0

    def _clip(self, x: Sequence[float]) -> List[float]:
        return [max(lo, min(hi, float(v))) for v, (lo, hi) in zip(x, self.bounds)]

    def ask(self) -> List[List[float]]:
        d = self.dim
        candidates: List[List[float]] = []
        for _ in range(self.lam):
            z = [self.rng.gauss(0.0, 1.0) for _ in range(d)]
            dz = [self.D[j] * z[j] for j in range(d)]
            y = [sum(self.B[i][j] * dz[j] for j in range(d)) for i in range(d)]
            cand = [self.mean[i] + self.sigma * y[i] for i in range(d)]
            candidates.append(self._clip(cand))
        return candidates

    def tell(self, candidates: Sequence[Sequence[float]], losses: Sequence[float]) -> Tuple[List[float], float]:
        d = self.dim
        order = sorted(range(len(losses)), key=lambda i: losses[i])
        old_mean = list(self.mean)
        new_mean = [0.0] * d
        for rank in range(self.mu):
            cand = candidates[order[rank]]
            w = self.weights[rank]
            for i in range(d):
                new_mean[i] += w * cand[i]
        self.mean = self._clip(new_mean)

        inv_sigma = 1.0 / max(self.sigma, 1e-12)
        y_w = [(self.mean[i] - old_mean[i]) * inv_sigma for i in range(d)]

        # C^{-1/2} y_w = B D^{-1} B^T y_w
        bt_yw = [sum(self.B[i][j] * y_w[i] for i in range(d)) for j in range(d)]
        dinv_bt_yw = [bt_yw[j] / max(self.D[j], 1e-12) for j in range(d)]
        cinv_yw = [sum(self.B[i][j] * dinv_bt_yw[j] for j in range(d)) for i in range(d)]

        c_s_fac = math.sqrt(self.cs * (2.0 - self.cs) * self.mu_eff)
        self.ps = [(1.0 - self.cs) * self.ps[i] + c_s_fac * cinv_yw[i] for i in range(d)]
        ps_norm = math.sqrt(sum(v * v for v in self.ps))

        self.gen += 1
        hsig_thresh = (1.4 + 2.0 / (d + 1.0)) * self.chi_n * math.sqrt(1.0 - (1.0 - self.cs) ** (2 * self.gen))
        hsig = 1.0 if ps_norm < hsig_thresh else 0.0
        c_c_fac = math.sqrt(self.cc * (2.0 - self.cc) * self.mu_eff)
        self.pc = [(1.0 - self.cc) * self.pc[i] + hsig * c_c_fac * y_w[i] for i in range(d)]

        # Rank-1 + Rank-mu covariance update
        c1a = self.c1 * (1.0 - (1.0 - hsig * hsig) * self.cc * (2.0 - self.cc))
        base_scale = max(0.0, 1.0 - c1a - self.cmu)
        new_C = [[base_scale * self.C[i][j] + self.c1 * self.pc[i] * self.pc[j] for j in range(d)] for i in range(d)]
        for rank in range(self.mu):
            cand = candidates[order[rank]]
            w = self.weights[rank]
            yi = [(cand[k] - old_mean[k]) * inv_sigma for k in range(d)]
            for i in range(d):
                for j in range(i + 1):
                    val = self.cmu * w * yi[i] * yi[j]
                    new_C[i][j] += val
                    if i != j:
                        new_C[j][i] += val
        self.C = new_C

        # Step-size control
        self.sigma *= math.exp(min(1.0, (self.cs / self.damps) * (ps_norm / self.chi_n - 1.0)))
        self.sigma = max(1e-6, min(1e3, self.sigma))

        evals, evecs = jacobi_eigh(self.C)
        self.D = [math.sqrt(max(1e-12, ev)) for ev in evals]
        self.B = evecs
        best_idx = order[0]
        return list(candidates[best_idx]), float(losses[best_idx])

    def optimize(self, fn: Callable[[List[float]], float], generations: int = 30) -> Tuple[List[float], float]:
        best_x = list(self.mean)
        best_loss = fn(best_x)
        for _ in range(generations):
            cands = self.ask()
            losses = [fn(c) for c in cands]
            gx, gl = self.tell(cands, losses)
            if gl < best_loss:
                best_x, best_loss = gx, gl
        return best_x, best_loss
