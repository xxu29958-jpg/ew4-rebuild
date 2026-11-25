#!/usr/bin/env python3
"""Offline Bayesian Combat/Siege/Withdrawal Calibration & C++20 Codegen Tool.

Implements Stanescu & Buro (AAAI AIIDE 2013) + MacKay (1992) Bayesian Logistic
Laplace approximation (probit predictive integral) and Empirical Bayes Ridge
evidence maximization for EW4 1805 operational combat/siege/withdrawal modeling.

Zero external dependencies (pure Python 3.11 standard library, deterministic IEEE
754 float64 linear algebra).

CLI:
  python tools/calibrate_combat_model.py --self-test
  python tools/calibrate_combat_model.py --input <harvest.tsv> --output-dir <dir> [--emit-cpp-inl <path>]
"""

from __future__ import annotations

import argparse
import csv
import json
import math
import random
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Dict, Iterable, List, Optional, Sequence, Tuple

FEATURE_COUNT = 26
DESIGN_DIM = FEATURE_COUNT + 1  # bias + f00..f25 = 27
PACKED_CHOL_LEN = DESIGN_DIM * (DESIGN_DIM + 1) // 2  # 378

FEATURE_NAMES: Tuple[str, ...] = tuple(f"f{i:02d}" for i in range(FEATURE_COUNT))
LEGACY_NO_SCSA_FEATURES: Tuple[str, ...] = (
    "f00", "f01", "f13", "f18", "f19", "f20", "f21", "f22", "f23"
)
LANCHESTER_SMOOTH_FEATURES: Tuple[str, ...] = ("f00", "f21", "f22", "f23")
DEFAULT_REGIONS: Tuple[str, ...] = (
    "europe_west", "europe_east", "levant_mena", "asia_india", "americas"
)
DEFAULT_LAMBDA_GRID: Tuple[float, ...] = (0.1, 0.3, 1.0, 3.0, 10.0, 30.0)
BINARY_HEADS: Tuple[Tuple[str, str, str], ...] = (
    ("siege_capture", "siege_capture_binary", "lanch_p_cap"),
    ("front_hold", "front_hold_binary", "lanch_p_hold"),
)
CONTINUOUS_HEADS: Tuple[Tuple[str, str, str], ...] = (
    ("friendly_attrition", "friendly_attrition_frac", "lanch_own_loss"),
    ("enemy_attrition", "enemy_attrition_frac", "lanch_foe_loss"),
    ("withdrawal_survival", "withdrawal_survival_frac", "lanch_withdraw_surv"),
)
Z_90_TWO_SIDED = 1.6448536269514722  # Phi^{-1}(0.95)
PI_OVER_8 = math.pi / 8.0


# ---------------------------------------------------------------------------
# Pure-Python Exact Numerical Linear Algebra (SPD Cholesky, Solve, Inversion)
# ---------------------------------------------------------------------------

def sigmoid(x: float) -> float:
    if x >= 0.0:
        if x > 500.0:
            return 1.0
        ex = math.exp(-x)
        return 1.0 / (1.0 + ex)
    if x < -500.0:
        return 0.0
    ex = math.exp(x)
    return ex / (1.0 + ex)


def log1pexp(x: float) -> float:
    if x > 35.0:
        return x
    if x < -35.0:
        return math.exp(x)
    return math.log1p(math.exp(x))


def dot(a: Sequence[float], b: Sequence[float]) -> float:
    return sum(x * y for x, y in zip(a, b))


def cholesky_decompose(mat: Sequence[Sequence[float]], jitter_tol: float = 1e-12) -> List[List[float]]:
    """Lower-triangular Cholesky decomposition A = L L^T for SPD matrix A."""
    n = len(mat)
    L = [[0.0] * n for _ in range(n)]
    jitter = 0.0
    for attempt in range(8):
        ok = True
        for i in range(n):
            row_i = L[i]
            for j in range(i):
                row_j = L[j]
                s = mat[i][j]
                for k in range(j):
                    s -= row_i[k] * row_j[k]
                row_i[j] = s / row_j[j]
            s = mat[i][i] + jitter
            for k in range(i):
                s -= row_i[k] * row_i[k]
            if s <= 0.0:
                ok = False
                break
            row_i[i] = math.sqrt(s)
        if ok:
            return L
        jitter = jitter_tol if jitter == 0.0 else jitter * 10.0
    raise ValueError("Matrix is not symmetric positive definite even after diagonal jitter")


def solve_cholesky(L: Sequence[Sequence[float]], b: Sequence[float]) -> List[float]:
    """Solve (L L^T) x = b given lower-triangular Cholesky factor L."""
    n = len(L)
    y = [0.0] * n
    for i in range(n):
        row = L[i]
        s = b[i]
        for k in range(i):
            s -= row[k] * y[k]
        y[i] = s / row[i]
    x = [0.0] * n
    for i in range(n - 1, -1, -1):
        s = y[i]
        for k in range(i + 1, n):
            s -= L[k][i] * x[k]
        x[i] = s / L[i][i]
    return x


def invert_spd_from_cholesky(L: Sequence[Sequence[float]]) -> List[List[float]]:
    """Compute exact symmetric inverse A^{-1} = (L^{-1})^T L^{-1} from A = L L^T."""
    n = len(L)
    Linv = [[0.0] * n for _ in range(n)]
    for i in range(n):
        inv_diag = 1.0 / L[i][i]
        Linv[i][i] = inv_diag
        for j in range(i):
            s = 0.0
            for k in range(j, i):
                s -= L[i][k] * Linv[k][j]
            Linv[i][j] = s * inv_diag
    inv = [[0.0] * n for _ in range(n)]
    for i in range(n):
        for j in range(i + 1):
            s = 0.0
            for k in range(i, n):
                s += Linv[k][i] * Linv[k][j]
            inv[i][j] = s
            inv[j][i] = s
    return inv


def pack_lower_triangular(L: Sequence[Sequence[float]]) -> List[float]:
    """Pack n x n lower-triangular matrix row-major into n*(n+1)//2 entries."""
    out: List[float] = []
    for r, row in enumerate(L):
        for c in range(r + 1):
            out.append(float(row[c]))
    return out


def packed_cholesky_quadform(L_packed: Sequence[float], z: Sequence[float]) -> float:
    """Compute ||L^T z||^2 = z^T (L L^T) z from row-major packed lower Cholesky L."""
    d = len(z)
    acc = [0.0] * d
    idx = 0
    for r in range(d):
        zr = z[r]
        for c in range(r + 1):
            acc[c] += L_packed[idx] * zr
            idx += 1
    return sum(v * v for v in acc)


def expand_subset_model(
    sub_w: Sequence[float],
    sub_L_packed: Sequence[float],
    feature_indices: Sequence[int],
    full_dim: int = DESIGN_DIM,
) -> Tuple[List[float], List[float]]:
    """Embed a subset-feature model into full DESIGN_DIM space for unified inference/export."""
    full_w = [0.0] * full_dim
    # Index 0 is bias, feature_indices are 0..25 mapped to design indices 1..26.
    map_idx = [0] + [fi + 1 for fi in feature_indices]
    for s_i, f_i in enumerate(map_idx):
        full_w[f_i] = float(sub_w[s_i])
    full_L = [[0.0] * full_dim for _ in range(full_dim)]
    idx = 0
    for sr in range(len(map_idx)):
        fr = map_idx[sr]
        for sc in range(sr + 1):
            fc = map_idx[sc]
            full_L[fr][fc] = float(sub_L_packed[idx])
            idx += 1
    return full_w, pack_lower_triangular(full_L)


# ---------------------------------------------------------------------------
# Data Loading, Zero-Leakage Seed Splitting, and Standardization
# ---------------------------------------------------------------------------

def load_harvest_tsv(path: Path) -> List[Dict[str, Any]]:
    rows: List[Dict[str, Any]] = []
    with path.open("r", encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh, delimiter="\t")
        if not reader.fieldnames:
            raise ValueError(f"Empty or headerless TSV: {path}")
        missing = [f for f in FEATURE_NAMES if f not in reader.fieldnames]
        if missing:
            raise ValueError(f"Missing feature columns in {path}: {missing[:5]}")
        for raw in reader:
            row: Dict[str, Any] = {
                "scenario": raw.get("scenario", ""),
                "seed": int(float(raw["seed"])),
                "round": int(float(raw.get("round", 0))),
                "horizon": int(float(raw.get("horizon", 1))),
                "country": int(float(raw.get("country", -1))),
                "region_group": (raw.get("region_group") or "unknown").strip(),
                "sector": int(float(raw.get("sector", -1))),
                "subfront_idx": int(float(raw.get("subfront_idx", 0))),
                "is_counterfactual": int(float(raw.get("is_counterfactual", 0))),
                "action_type": (raw.get("action_type") or "").strip(),
                "own_str_t0": float(raw.get("own_str_t0", 0.0)),
                "enemy_str_t0": float(raw.get("enemy_str_t0", 0.0)),
                "target_tile": int(float(raw.get("target_tile", -1))),
                "key_city_tile": int(float(raw.get("key_city_tile", -1))),
                "features": [float(raw[f]) for f in FEATURE_NAMES],
                "friendly_attrition_frac": float(raw.get("friendly_attrition_frac", -1.0)),
                "enemy_attrition_frac": float(raw.get("enemy_attrition_frac", -1.0)),
                "siege_capture_binary": int(float(raw.get("siege_capture_binary", -1))),
                "front_hold_binary": int(float(raw.get("front_hold_binary", -1))),
                "withdrawal_survival_frac": float(raw.get("withdrawal_survival_frac", -1.0)),
                "net_city_delta": float(raw.get("net_city_delta", 0.0)),
                "lanch_p_cap": float(raw.get("lanch_p_cap", 0.5)),
                "lanch_p_hold": float(raw.get("lanch_p_hold", 0.5)),
                "lanch_own_loss": float(raw.get("lanch_own_loss", 0.0)),
                "lanch_foe_loss": float(raw.get("lanch_foe_loss", 0.0)),
            }
            # Derived Lanchester survival proxy for withdrawal head benchmarking
            row["lanch_withdraw_surv"] = max(0.0, min(1.0, 1.0 - row["lanch_own_loss"]))
            rows.append(row)
    return rows


def split_seeds_zero_leakage(
    rows: Sequence[Dict[str, Any]],
    train_seeds: Optional[Sequence[int]] = None,
    val_seeds: Optional[Sequence[int]] = None,
    test_seeds: Optional[Sequence[int]] = None,
    split_rng_seed: int = 1805,
) -> Tuple[List[int], List[int], List[int]]:
    unique_seeds = sorted({int(r["seed"]) for r in rows})
    if not unique_seeds:
        raise ValueError("No rows / seeds found in dataset")

    if train_seeds is not None or val_seeds is not None or test_seeds is not None:
        if train_seeds is None or val_seeds is None or test_seeds is None:
            raise ValueError("Provide all three of --train-seeds, --val-seeds, --test-seeds together")
        tr = sorted(set(train_seeds))
        va = sorted(set(val_seeds))
        te = sorted(set(test_seeds))
    else:
        perm = list(unique_seeds)
        rng = random.Random(split_rng_seed)
        rng.shuffle(perm)
        n = len(perm)
        if n < 3:
            raise ValueError(f"Need at least 3 distinct seeds for zero-leakage train/val/test split, got {n}")
        n_test = max(1, int(round(0.20 * n)))
        n_val = max(1, int(round(0.20 * n)))
        if n_test + n_val >= n:
            n_test = 1
            n_val = 1
        n_train = n - n_val - n_test
        tr = sorted(perm[:n_train])
        va = sorted(perm[n_train:n_train + n_val])
        te = sorted(perm[n_train + n_val:])

    s_tr, s_va, s_te = set(tr), set(va), set(te)
    if (s_tr & s_va) or (s_tr & s_te) or (s_va & s_te):
        raise ValueError("Seed leakage detected: train/val/test seed sets overlap!")
    return tr, va, te


def filter_rows_by_seeds(rows: Sequence[Dict[str, Any]], seeds: Iterable[int]) -> List[Dict[str, Any]]:
    seed_set = set(seeds)
    return [r for r in rows if r["seed"] in seed_set]


def fit_standardizer(train_rows: Sequence[Dict[str, Any]]) -> Tuple[List[float], List[float]]:
    """Compute (mean, std) strictly on the Training split only."""
    n = len(train_rows)
    if n == 0:
        raise ValueError("Cannot fit standardizer on empty training split")
    means = [0.0] * FEATURE_COUNT
    for r in train_rows:
        feats = r["features"]
        for j in range(FEATURE_COUNT):
            means[j] += feats[j]
    means = [m / n for m in means]

    vars_ = [0.0] * FEATURE_COUNT
    for r in train_rows:
        feats = r["features"]
        for j in range(FEATURE_COUNT):
            d = feats[j] - means[j]
            vars_[j] += d * d
    stds = [max(math.sqrt(v / max(1, n)), 1e-6) for v in vars_]
    return means, stds


def build_design_matrix(
    rows: Sequence[Dict[str, Any]],
    means: Sequence[float],
    stds: Sequence[float],
    feature_indices: Sequence[int],
) -> List[List[float]]:
    Z: List[List[float]] = []
    for r in rows:
        feats = r["features"]
        z = [1.0]
        for j in feature_indices:
            z.append((feats[j] - means[j]) / stds[j])
        Z.append(z)
    return Z


# ---------------------------------------------------------------------------
# Exact Bayesian Models: Laplace Logistic + MacKay Probit & Empirical Bayes Ridge
# ---------------------------------------------------------------------------

@dataclass
class LaplaceLogisticModel:
    weights: List[float]
    cholesky_lower_packed: List[float]
    l2_lambda: float
    temperature: float
    grad_inf_norm: float
    iterations: int
    train_n: int
    val_log_loss_pre_temp: float
    val_ece_pre_temp: float
    val_log_loss_post_temp: float
    feature_indices: List[int]
    fitted: bool = True

    def predict_proba(self, Z: Sequence[Sequence[float]]) -> List[float]:
        inv_t = 1.0 / max(self.temperature, 1e-4)
        out: List[float] = []
        w = self.weights
        Lp = self.cholesky_lower_packed
        for z in Z:
            mu = dot(w, z)
            var_a = packed_cholesky_quadform(Lp, z)
            denom = math.sqrt(1.0 + PI_OVER_8 * max(0.0, var_a))
            out.append(sigmoid((mu * inv_t) / denom))
        return out


@dataclass
class EmpiricalBayesRidgeModel:
    weights: List[float]
    cholesky_lower_packed: List[float]
    alpha: float
    beta: float
    noise_variance: float
    gamma_effective: float
    log_evidence: float
    iterations: int
    train_n: int
    feature_indices: List[int]
    fitted: bool = True

    def predict(self, Z: Sequence[Sequence[float]], clip_unit: bool = True) -> Tuple[List[float], List[float]]:
        means: List[float] = []
        stds: List[float] = []
        w = self.weights
        Lp = self.cholesky_lower_packed
        nv = self.noise_variance
        for z in Z:
            mu = dot(w, z)
            if clip_unit:
                mu = max(0.0, min(1.0, mu))
            var_p = nv + packed_cholesky_quadform(Lp, z)
            means.append(mu)
            stds.append(math.sqrt(max(1e-12, var_p)))
        return means, stds


def fit_laplace_logistic_single(
    Z: Sequence[Sequence[float]],
    y: Sequence[int],
    l2_lambda: float,
    max_iter: int = 80,
    grad_tol: float = 1e-10,
    w_init: Optional[Sequence[float]] = None,
) -> Tuple[List[float], List[float], float, int]:
    """Damped Newton-Raphson (IRLS) MAP fit + Laplace covariance Cholesky factor."""
    n = len(Z)
    if n == 0:
        raise ValueError("Empty design matrix in fit_laplace_logistic_single")
    d = len(Z[0])
    lam0 = min(1e-4, 0.01 * l2_lambda)
    prior_diag = [lam0] + [l2_lambda] * (d - 1)

    if w_init is not None and len(w_init) == d:
        w = list(w_init)
    else:
        p_bar = max(1e-4, min(1.0 - 1e-4, sum(y) / n))
        w = [0.0] * d
        w[0] = math.log(p_bar / (1.0 - p_bar))

    _dot = dot
    _sig = sigmoid
    _l1pe = log1pexp

    def objective(wv: Sequence[float]) -> float:
        nll = 0.0
        for i in range(n):
            eta = _dot(wv, Z[i])
            nll += _l1pe(eta) - y[i] * eta
        reg = 0.5 * sum(prior_diag[j] * wv[j] * wv[j] for j in range(d))
        return nll + reg

    def grad_only(wv: Sequence[float]) -> List[float]:
        gv = [prior_diag[j] * wv[j] for j in range(d)]
        for i in range(n):
            zi = Z[i]
            diff = _sig(_dot(wv, zi)) - y[i]
            for a in range(d):
                gv[a] += diff * zi[a]
        return gv

    cur_obj = objective(w)
    grad_inf = float("inf")
    iters = 0

    for it in range(1, max_iter + 1):
        iters = it
        g = [prior_diag[j] * w[j] for j in range(d)]
        H = [[0.0] * d for _ in range(d)]
        for j in range(d):
            H[j][j] = prior_diag[j]

        for i in range(n):
            zi = Z[i]
            p = _sig(_dot(w, zi))
            diff = p - y[i]
            wi = p * (1.0 - p)
            if wi < 1e-12:
                wi = 1e-12
            for a in range(d):
                za = zi[a]
                g[a] += diff * za
                wza = wi * za
                Ha = H[a]
                for b in range(a + 1):
                    Ha[b] += wza * zi[b]
        for a in range(d):
            for b in range(a + 1, d):
                H[a][b] = H[b][a]

        grad_inf = max(abs(v) for v in g)
        if grad_inf < grad_tol:
            break

        L_H = cholesky_decompose(H)
        neg_g = [-v for v in g]
        step = solve_cholesky(L_H, neg_g)
        directional = _dot(g, step)
        if directional >= 0.0:
            step = neg_g
            directional = -_dot(g, g)

        # Near-optimum guard: float64 objective rounding can mask true Newton progress when
        # |g^T step| is near ULP * |cur_obj|; accept full Newton step if ||g||_inf shrinks.
        near_opt = abs(directional) <= 1e-9 * max(1.0, abs(cur_obj))
        if near_opt:
            cand_full = [w[j] + step[j] for j in range(d)]
            cand_g = grad_only(cand_full)
            cand_gnorm = max(abs(v) for v in cand_g)
            if cand_gnorm < grad_inf:
                w = cand_full
                cur_obj = objective(w)
                grad_inf = cand_gnorm
                if grad_inf < grad_tol:
                    break
                continue

        # Backtracking Armijo line search
        alpha = 1.0
        accepted = False
        for _ in range(30):
            cand = [w[j] + alpha * step[j] for j in range(d)]
            cand_obj = objective(cand)
            if cand_obj <= cur_obj + 1e-4 * alpha * directional:
                w = cand
                cur_obj = cand_obj
                accepted = True
                break
            alpha *= 0.5
        if not accepted:
            break

    # Final exact Hessian at MAP w_MAP
    H_final = [[0.0] * d for _ in range(d)]
    g_final = [prior_diag[j] * w[j] for j in range(d)]
    for j in range(d):
        H_final[j][j] = prior_diag[j]
    for i in range(n):
        zi = Z[i]
        p = _sig(_dot(w, zi))
        diff = p - y[i]
        wi = p * (1.0 - p)
        if wi < 1e-12:
            wi = 1e-12
        for a in range(d):
            za = zi[a]
            g_final[a] += diff * za
            wza = wi * za
            Ha = H_final[a]
            for b in range(a + 1):
                Ha[b] += wza * zi[b]
    for a in range(d):
        for b in range(a + 1, d):
            H_final[a][b] = H_final[b][a]
    grad_inf = max(abs(v) for v in g_final)

    L_H = cholesky_decompose(H_final)
    Sigma_N = invert_spd_from_cholesky(L_H)
    L_cov = cholesky_decompose(Sigma_N)
    L_packed = pack_lower_triangular(L_cov)
    return w, L_packed, grad_inf, iters


def fit_temperature_1d(
    Z_val: Sequence[Sequence[float]],
    y_val: Sequence[int],
    weights: Sequence[float],
    L_packed: Sequence[float],
) -> float:
    """1D golden-section search for validation temperature T in [0.25, 5.0]."""
    if not Z_val:
        return 1.0
    mus = [dot(weights, z) for z in Z_val]
    denoms = [math.sqrt(1.0 + PI_OVER_8 * max(0.0, packed_cholesky_quadform(L_packed, z))) for z in Z_val]
    n = len(y_val)

    def val_nll(log_t: float) -> float:
        inv_t = math.exp(-log_t)
        loss = 0.0
        for i in range(n):
            p = sigmoid((mus[i] * inv_t) / denoms[i])
            p = max(1e-7, min(1.0 - 1e-7, p))
            yi = y_val[i]
            loss -= yi * math.log(p) + (1 - yi) * math.log(1.0 - p)
        return loss / n

    lo = math.log(0.25)
    hi = math.log(5.0)
    gr = (math.sqrt(5.0) - 1.0) * 0.5
    c = hi - gr * (hi - lo)
    d_pt = lo + gr * (hi - lo)
    fc = val_nll(c)
    fd = val_nll(d_pt)
    for _ in range(50):
        if fc < fd:
            hi = d_pt
            d_pt = c
            fd = fc
            c = hi - gr * (hi - lo)
            fc = val_nll(c)
        else:
            lo = c
            c = d_pt
            fc = fd
            d_pt = lo + gr * (hi - lo)
            fd = val_nll(d_pt)
    best_log_t = 0.5 * (lo + hi)
    if val_nll(best_log_t) < val_nll(0.0) - 1e-6:
        return math.exp(best_log_t)
    return 1.0


def fit_laplace_logistic_tuned(
    Z_train: Sequence[Sequence[float]],
    y_train: Sequence[int],
    Z_val: Sequence[Sequence[float]],
    y_val: Sequence[int],
    feature_indices: Sequence[int],
    lambda_grid: Sequence[float] = DEFAULT_LAMBDA_GRID,
    temp_ece_threshold: float = 0.02,
) -> LaplaceLogisticModel:
    best_model: Optional[LaplaceLogisticModel] = None
    best_val_ll = float("inf")
    prev_w: Optional[List[float]] = None

    # Sweep from largest regularization downward with warm starts (strictly convex -> identical MAP, ~3x faster)
    for lam in sorted(lambda_grid, reverse=True):
        w, Lp, gnorm, iters = fit_laplace_logistic_single(Z_train, y_train, lam, w_init=prev_w)
        prev_w = w
        cand = LaplaceLogisticModel(
            weights=w,
            cholesky_lower_packed=Lp,
            l2_lambda=lam,
            temperature=1.0,
            grad_inf_norm=gnorm,
            iterations=iters,
            train_n=len(y_train),
            val_log_loss_pre_temp=0.0,
            val_ece_pre_temp=0.0,
            val_log_loss_post_temp=0.0,
            feature_indices=list(feature_indices),
        )
        if Z_val:
            val_p = cand.predict_proba(Z_val)
            m = evaluate_binary_metrics(y_val, val_p)
            cand.val_log_loss_pre_temp = m["log_loss"]
            cand.val_ece_pre_temp = m["ece_10bin"]
            cand.val_log_loss_post_temp = m["log_loss"]
            score = m["log_loss"]
        else:
            tr_p = cand.predict_proba(Z_train)
            m = evaluate_binary_metrics(y_train, tr_p)
            cand.val_log_loss_pre_temp = m["log_loss"]
            cand.val_ece_pre_temp = m["ece_10bin"]
            cand.val_log_loss_post_temp = m["log_loss"]
            score = m["log_loss"]

        if score < best_val_ll:
            best_val_ll = score
            best_model = cand

    assert best_model is not None
    if Z_val and best_model.val_ece_pre_temp > temp_ece_threshold:
        T = fit_temperature_1d(Z_val, y_val, best_model.weights, best_model.cholesky_lower_packed)
        best_model.temperature = T
        val_p_post = best_model.predict_proba(Z_val)
        best_model.val_log_loss_post_temp = evaluate_binary_metrics(y_val, val_p_post)["log_loss"]
    return best_model


def fit_empirical_bayes_ridge(
    Z: Sequence[Sequence[float]],
    y: Sequence[float],
    feature_indices: Sequence[int],
    max_iter: int = 200,
    tol: float = 1e-8,
) -> EmpiricalBayesRidgeModel:
    """MacKay fixed-point Evidence Maximization for Bayesian Linear Regression."""
    n = len(Z)
    if n == 0:
        raise ValueError("Empty design matrix in fit_empirical_bayes_ridge")
    d = len(Z[0])
    d_feat = max(1, d - 1)

    # Precompute Z^T Z and Z^T y
    ZtZ = [[0.0] * d for _ in range(d)]
    Zty = [0.0] * d
    y_mean = sum(y) / n
    y_var = sum((yi - y_mean) ** 2 for yi in y) / max(1, n)
    for i in range(n):
        zi = Z[i]
        yi = y[i]
        for a in range(d):
            za = zi[a]
            Zty[a] += za * yi
            row_a = ZtZ[a]
            for b in range(a + 1):
                row_a[b] += za * zi[b]
    for a in range(d):
        for b in range(a + 1, d):
            ZtZ[a][b] = ZtZ[b][a]

    alpha0 = 1e-4
    alpha = 1.0
    beta = 1.0 / max(y_var, 1e-4)

    m_N = [0.0] * d
    S_N = [[0.0] * d for _ in range(d)]
    L_A = [[0.0] * d for _ in range(d)]
    gamma_total = float(d)
    iters = 0

    for it in range(1, max_iter + 1):
        iters = it
        A = [[beta * ZtZ[a][b] for b in range(d)] for a in range(d)]
        A[0][0] += alpha0
        for j in range(1, d):
            A[j][j] += alpha

        L_A = cholesky_decompose(A)
        S_N = invert_spd_from_cholesky(L_A)
        rhs = [beta * v for v in Zty]
        m_N = solve_cholesky(L_A, rhs)

        # Effective number of well-determined parameters (Bishop PRML Eq. 3.91)
        gamma_feat = sum(max(0.0, 1.0 - alpha * S_N[j][j]) for j in range(1, d))
        gamma_0 = max(0.0, 1.0 - alpha0 * S_N[0][0])
        gamma_total = gamma_0 + gamma_feat

        w_feat_norm2 = sum(m_N[j] * m_N[j] for j in range(1, d))
        rss = 0.0
        for i in range(n):
            err = y[i] - dot(m_N, Z[i])
            rss += err * err

        new_alpha = max(1e-4, min(1e6, max(gamma_feat, 1e-6) / (w_feat_norm2 + 1e-12)))
        denom_beta = max(n - gamma_total, 1.0)
        new_beta = max(1e-4, min(1e6, denom_beta / max(rss, 1e-12)))

        rel_a = abs(new_alpha - alpha) / max(alpha, 1e-12)
        rel_b = abs(new_beta - beta) / max(beta, 1e-12)
        alpha, beta = new_alpha, new_beta
        if max(rel_a, rel_b) < tol:
            break

    # Final posterior precision A, covariance S_N, and exact log marginal likelihood
    A = [[beta * ZtZ[a][b] for b in range(d)] for a in range(d)]
    A[0][0] += alpha0
    for j in range(1, d):
        A[j][j] += alpha
    L_A = cholesky_decompose(A)
    S_N = invert_spd_from_cholesky(L_A)
    m_N = solve_cholesky(L_A, [beta * v for v in Zty])
    L_cov = cholesky_decompose(S_N)
    L_packed = pack_lower_triangular(L_cov)

    rss = sum((y[i] - dot(m_N, Z[i])) ** 2 for i in range(n))
    w_feat_norm2 = sum(m_N[j] * m_N[j] for j in range(1, d))
    E_m = 0.5 * beta * rss + 0.5 * alpha * w_feat_norm2 + 0.5 * alpha0 * (m_N[0] ** 2)
    log_det_A = 2.0 * sum(math.log(max(L_A[j][j], 1e-300)) for j in range(d))
    log_ev = (
        0.5 * (d - 1) * math.log(alpha)
        + 0.5 * math.log(alpha0)
        + 0.5 * n * math.log(beta)
        - E_m
        - 0.5 * log_det_A
        - 0.5 * n * math.log(2.0 * math.pi)
    )
    gamma_total = (1.0 - alpha0 * S_N[0][0]) + sum(1.0 - alpha * S_N[j][j] for j in range(1, d))

    return EmpiricalBayesRidgeModel(
        weights=m_N,
        cholesky_lower_packed=L_packed,
        alpha=alpha,
        beta=beta,
        noise_variance=1.0 / beta,
        gamma_effective=gamma_total,
        log_evidence=log_ev,
        iterations=iters,
        train_n=n,
        feature_indices=list(feature_indices),
    )


# ---------------------------------------------------------------------------
# Evaluation Metrics (Murphy Brier Decomposition, Log-Loss, ECE, AUROC, PI90)
# ---------------------------------------------------------------------------

def compute_auroc(y_true: Sequence[int], p_pred: Sequence[float]) -> Optional[float]:
    n = len(y_true)
    n_pos = sum(1 for y in y_true if y == 1)
    n_neg = n - n_pos
    if n_pos == 0 or n_neg == 0:
        return None
    paired = sorted(zip(p_pred, y_true), key=lambda t: t[0])
    rank_sum_pos = 0.0
    i = 0
    while i < n:
        j = i
        while j + 1 < n and paired[j + 1][0] == paired[i][0]:
            j += 1
        avg_rank = 0.5 * (i + j) + 1.0
        for k in range(i, j + 1):
            if paired[k][1] == 1:
                rank_sum_pos += avg_rank
        i = j + 1
    u_stat = rank_sum_pos - n_pos * (n_pos + 1) * 0.5
    return u_stat / (n_pos * n_neg)


def evaluate_binary_metrics(y_true: Sequence[int], p_pred: Sequence[float], n_bins: int = 10) -> Dict[str, Any]:
    n = len(y_true)
    if n == 0:
        return {"n": 0}
    y_bar = sum(y_true) / n
    brier = 0.0
    log_loss = 0.0
    correct = 0
    bins_p: List[List[float]] = [[] for _ in range(n_bins)]
    bins_y: List[List[int]] = [[] for _ in range(n_bins)]

    for yi, pi_raw in zip(y_true, p_pred):
        pi = max(0.0, min(1.0, float(pi_raw)))
        brier += (pi - yi) ** 2
        pc = max(1e-7, min(1.0 - 1e-7, pi))
        log_loss -= yi * math.log(pc) + (1 - yi) * math.log(1.0 - pc)
        if (1 if pi >= 0.5 else 0) == yi:
            correct += 1
        b_idx = min(n_bins - 1, int(pi * n_bins))
        bins_p[b_idx].append(pi)
        bins_y[b_idx].append(yi)

    brier /= n
    log_loss /= n
    accuracy = correct / n

    # 10-bin ECE and Murphy (1973) Brier decomposition (REL - RES + UNC)
    ece = 0.0
    rel = 0.0
    res = 0.0
    binned_brier = 0.0
    for k in range(n_bins):
        nk = len(bins_p[k])
        if nk == 0:
            continue
        p_k = sum(bins_p[k]) / nk
        y_k = sum(bins_y[k]) / nk
        w_k = nk / n
        ece += w_k * abs(p_k - y_k)
        rel += w_k * ((p_k - y_k) ** 2)
        res += w_k * ((y_k - y_bar) ** 2)
        for yj in bins_y[k]:
            binned_brier += (p_k - yj) ** 2
    binned_brier /= n
    unc = y_bar * (1.0 - y_bar)

    return {
        "n": n,
        "base_rate": y_bar,
        "brier": brier,
        "brier_binned": binned_brier,
        "brier_murphy_rel": rel,
        "brier_murphy_res": res,
        "brier_murphy_unc": unc,
        "log_loss": log_loss,
        "ece_10bin": ece,
        "auroc": compute_auroc(y_true, p_pred),
        "accuracy": accuracy,
    }


def evaluate_continuous_metrics(
    y_true: Sequence[float],
    y_pred: Sequence[float],
    pred_std: Optional[Sequence[float]] = None,
) -> Dict[str, Any]:
    n = len(y_true)
    if n == 0:
        return {"n": 0}
    y_bar = sum(y_true) / n
    sse = 0.0
    sae = 0.0
    sst = 0.0
    for yi, yh in zip(y_true, y_pred):
        err = yh - yi
        sse += err * err
        sae += abs(err)
        sst += (yi - y_bar) ** 2
    rmse = math.sqrt(sse / n)
    mae = sae / n
    r2 = 1.0 - (sse / sst) if sst > 1e-12 else 0.0

    pi90_cov: Optional[float] = None
    mean_std: Optional[float] = None
    if pred_std is not None:
        covered = 0
        for yi, yh, sd in zip(y_true, y_pred, pred_std):
            half = Z_90_TWO_SIDED * sd
            if (yh - half) <= yi <= (yh + half):
                covered += 1
        pi90_cov = covered / n
        mean_std = sum(pred_std) / n

    return {
        "n": n,
        "rmse": rmse,
        "mae": mae,
        "r2": r2,
        "pi90_coverage": pi90_cov,
        "mean_pred_std": mean_std,
    }


# ---------------------------------------------------------------------------
# Full 4-Model Training, Holdout Test Benchmark, and 5-Fold LRO-CV Pipeline
# ---------------------------------------------------------------------------

def feature_indices_for(names: Sequence[str]) -> List[int]:
    lookup = {name: i for i, name in enumerate(FEATURE_NAMES)}
    return [lookup[name] for name in names]


MODEL_SPECS: Dict[str, Optional[List[int]]] = {
    "lanchester_current": None,
    "lanchester_smooth_baseline": feature_indices_for(LANCHESTER_SMOOTH_FEATURES),
    "bayesian_no_scsa": feature_indices_for(LEGACY_NO_SCSA_FEATURES),
    "bayesian_scsa_full": list(range(FEATURE_COUNT)),
}


def train_and_evaluate_split(
    train_rows: Sequence[Dict[str, Any]],
    val_rows: Sequence[Dict[str, Any]],
    test_rows: Sequence[Dict[str, Any]],
    lambda_grid: Sequence[float] = DEFAULT_LAMBDA_GRID,
    temp_ece_threshold: float = 0.02,
    min_rows_per_head: int = 10,
) -> Tuple[Dict[str, Any], Dict[str, Any], Tuple[List[float], List[float]]]:
    """Fit all 4 models on (train, val) and evaluate on test. Returns (metrics, full_models, standardizer)."""
    means, stds = fit_standardizer(train_rows)
    metrics_by_model: Dict[str, Dict[str, Any]] = {m: {} for m in MODEL_SPECS}
    full_models: Dict[str, Any] = {}

    # Binary heads
    for head_name, target_col, lanch_col in BINARY_HEADS:
        tr_h = [r for r in train_rows if r[target_col] in (0, 1)]
        va_h = [r for r in val_rows if r[target_col] in (0, 1)]
        te_h = [r for r in test_rows if r[target_col] in (0, 1)]
        y_tr = [int(r[target_col]) for r in tr_h]
        y_va = [int(r[target_col]) for r in va_h]
        y_te = [int(r[target_col]) for r in te_h]

        for model_name, feat_idx in MODEL_SPECS.items():
            if not te_h or len(tr_h) < min_rows_per_head or len(set(y_tr)) < 2:
                metrics_by_model[model_name][head_name] = {"n": len(te_h), "skipped": True}
                continue
            if feat_idx is None:
                p_te = [max(0.0, min(1.0, float(r[lanch_col]))) for r in te_h]
                metrics_by_model[model_name][head_name] = evaluate_binary_metrics(y_te, p_te)
            else:
                Z_tr = build_design_matrix(tr_h, means, stds, feat_idx)
                Z_va = build_design_matrix(va_h, means, stds, feat_idx)
                Z_te = build_design_matrix(te_h, means, stds, feat_idx)
                mdl = fit_laplace_logistic_tuned(
                    Z_tr, y_tr, Z_va, y_va, feat_idx, lambda_grid, temp_ece_threshold
                )
                p_te = mdl.predict_proba(Z_te)
                m = evaluate_binary_metrics(y_te, p_te)
                m["l2_lambda"] = mdl.l2_lambda
                m["temperature"] = mdl.temperature
                m["grad_inf_norm"] = mdl.grad_inf_norm
                m["iterations"] = mdl.iterations
                metrics_by_model[model_name][head_name] = m
                if model_name == "bayesian_scsa_full":
                    full_models[head_name] = mdl

    # Continuous heads
    for head_name, target_col, lanch_col in CONTINUOUS_HEADS:
        tr_h = [r for r in train_rows if r[target_col] >= 0.0]
        va_h = [r for r in val_rows if r[target_col] >= 0.0]
        te_h = [r for r in test_rows if r[target_col] >= 0.0]
        # Empirical Bayes ridge uses marginal likelihood directly; train+val are never leaked into test,
        # and to keep strict comparability we fit on train_rows only.
        y_tr = [float(r[target_col]) for r in tr_h]
        y_te = [float(r[target_col]) for r in te_h]

        for model_name, feat_idx in MODEL_SPECS.items():
            if not te_h or len(tr_h) < min_rows_per_head:
                metrics_by_model[model_name][head_name] = {"n": len(te_h), "skipped": True}
                continue
            if feat_idx is None:
                pred_te = [max(0.0, min(1.0, float(r[lanch_col]))) for r in te_h]
                metrics_by_model[model_name][head_name] = evaluate_continuous_metrics(y_te, pred_te, None)
            else:
                Z_tr = build_design_matrix(tr_h, means, stds, feat_idx)
                Z_te = build_design_matrix(te_h, means, stds, feat_idx)
                mdl = fit_empirical_bayes_ridge(Z_tr, y_tr, feat_idx)
                mu_te, sd_te = mdl.predict(Z_te, clip_unit=True)
                m = evaluate_continuous_metrics(y_te, mu_te, sd_te)
                m["alpha"] = mdl.alpha
                m["beta"] = mdl.beta
                m["noise_variance"] = mdl.noise_variance
                m["gamma_effective"] = mdl.gamma_effective
                m["log_evidence"] = mdl.log_evidence
                m["iterations"] = mdl.iterations
                metrics_by_model[model_name][head_name] = m
                if model_name == "bayesian_scsa_full":
                    full_models[head_name] = mdl

    return metrics_by_model, full_models, (means, stds)


def run_lro_cv(
    rows: Sequence[Dict[str, Any]],
    lambda_grid: Sequence[float] = DEFAULT_LAMBDA_GRID,
    temp_ece_threshold: float = 0.02,
    min_rows_per_head: int = 10,
) -> Dict[str, Any]:
    """5-fold Leave-Region-Out Cross-Validation verifying zero geographic overfitting."""
    present_regions = sorted({r["region_group"] for r in rows})
    regions = [rg for rg in DEFAULT_REGIONS if rg in present_regions]
    for rg in present_regions:
        if rg not in regions:
            regions.append(rg)

    oof_bin: Dict[str, Dict[str, Tuple[List[int], List[float]]]] = {
        m: {h: ([], []) for h, _, _ in BINARY_HEADS} for m in MODEL_SPECS
    }
    oof_cont: Dict[str, Dict[str, Tuple[List[float], List[float], List[float]]]] = {
        m: {h: ([], [], []) for h, _, _ in CONTINUOUS_HEADS} for m in MODEL_SPECS
    }
    per_region: Dict[str, Any] = {}

    for region in regions:
        test_r = [r for r in rows if r["region_group"] == region]
        rem_r = [r for r in rows if r["region_group"] != region]
        if not test_r or not rem_r:
            continue

        # Inner seed-grouped 80/20 train/val split on remaining regions
        rem_seeds = sorted({int(r["seed"]) for r in rem_r})
        rng = random.Random(1805 + len(region) * 31)
        perm = list(rem_seeds)
        rng.shuffle(perm)
        if len(perm) >= 2:
            n_val = max(1, int(round(0.20 * len(perm))))
            val_seeds = set(perm[:n_val])
            tr_seeds = set(perm[n_val:])
            tr_r = [r for r in rem_r if r["seed"] in tr_seeds]
            va_r = [r for r in rem_r if r["seed"] in val_seeds]
        else:
            tr_r, va_r = rem_r, []

        means, stds = fit_standardizer(tr_r)
        fold_metrics: Dict[str, Dict[str, Any]] = {m: {} for m in MODEL_SPECS}

        for head_name, target_col, lanch_col in BINARY_HEADS:
            tr_h = [r for r in tr_r if r[target_col] in (0, 1)]
            va_h = [r for r in va_r if r[target_col] in (0, 1)]
            te_h = [r for r in test_r if r[target_col] in (0, 1)]
            y_tr = [int(r[target_col]) for r in tr_h]
            y_va = [int(r[target_col]) for r in va_h]
            y_te = [int(r[target_col]) for r in te_h]
            if not te_h or len(tr_h) < min_rows_per_head or len(set(y_tr)) < 2:
                continue
            for model_name, feat_idx in MODEL_SPECS.items():
                if feat_idx is None:
                    p_te = [max(0.0, min(1.0, float(r[lanch_col]))) for r in te_h]
                else:
                    Z_tr = build_design_matrix(tr_h, means, stds, feat_idx)
                    Z_va = build_design_matrix(va_h, means, stds, feat_idx)
                    Z_te = build_design_matrix(te_h, means, stds, feat_idx)
                    mdl = fit_laplace_logistic_tuned(
                        Z_tr, y_tr, Z_va, y_va, feat_idx, lambda_grid, temp_ece_threshold
                    )
                    p_te = mdl.predict_proba(Z_te)
                oof_bin[model_name][head_name][0].extend(y_te)
                oof_bin[model_name][head_name][1].extend(p_te)
                fold_metrics[model_name][head_name] = evaluate_binary_metrics(y_te, p_te)

        for head_name, target_col, lanch_col in CONTINUOUS_HEADS:
            tr_h = [r for r in tr_r if r[target_col] >= 0.0]
            te_h = [r for r in test_r if r[target_col] >= 0.0]
            y_tr = [float(r[target_col]) for r in tr_h]
            y_te = [float(r[target_col]) for r in te_h]
            if not te_h or len(tr_h) < min_rows_per_head:
                continue
            for model_name, feat_idx in MODEL_SPECS.items():
                if feat_idx is None:
                    mu_te = [max(0.0, min(1.0, float(r[lanch_col]))) for r in te_h]
                    sd_te: Optional[List[float]] = None
                else:
                    Z_tr = build_design_matrix(tr_h, means, stds, feat_idx)
                    Z_te = build_design_matrix(te_h, means, stds, feat_idx)
                    mdl = fit_empirical_bayes_ridge(Z_tr, y_tr, feat_idx)
                    mu_te, sd_te = mdl.predict(Z_te, clip_unit=True)
                oof_cont[model_name][head_name][0].extend(y_te)
                oof_cont[model_name][head_name][1].extend(mu_te)
                if sd_te is not None:
                    oof_cont[model_name][head_name][2].extend(sd_te)
                fold_metrics[model_name][head_name] = evaluate_continuous_metrics(y_te, mu_te, sd_te)

        per_region[region] = {"n_rows": len(test_r), "metrics": fold_metrics}

    aggregate: Dict[str, Dict[str, Any]] = {m: {} for m in MODEL_SPECS}
    for model_name in MODEL_SPECS:
        for head_name, _, _ in BINARY_HEADS:
            yt, pp = oof_bin[model_name][head_name]
            aggregate[model_name][head_name] = evaluate_binary_metrics(yt, pp) if yt else {"n": 0, "skipped": True}
        for head_name, _, _ in CONTINUOUS_HEADS:
            yt, yp, sd = oof_cont[model_name][head_name]
            aggregate[model_name][head_name] = (
                evaluate_continuous_metrics(yt, yp, sd if len(sd) == len(yt) else None)
                if yt else {"n": 0, "skipped": True}
            )

    return {"regions": regions, "aggregate": aggregate, "per_region": per_region}


# ---------------------------------------------------------------------------
# C++20 Codegen (`src/rules/calibrated_combat_weights.inl`)
# ---------------------------------------------------------------------------

def fmt_f32(val: float) -> str:
    """Format finite float32 literal with explicit 'f' suffix (/W4 /WX & -Wpedantic safe)."""
    if not math.isfinite(val):
        val = 0.0
    if abs(val) < 1e-35:
        return "0.0f"
    s = f"{val:.8g}"
    if "e" not in s and "E" not in s and "." not in s:
        s += ".0"
    return s + "f"


def format_cpp_array(values: Sequence[float], indent: str = "        ", per_line: int = 6) -> str:
    lines: List[str] = []
    n = len(values)
    for start in range(0, n, per_line):
        chunk = [fmt_f32(v) for v in values[start:start + per_line]]
        comma = "," if (start + per_line) < n else ""
        lines.append(indent + ", ".join(chunk) + comma)
    return "\n".join(lines)


def emit_cpp_inl(
    out_path: Path,
    standardizer: Tuple[List[float], List[float]],
    full_models: Dict[str, Any],
    provenance: Dict[str, Any],
) -> None:
    """Emit warning-free C++20 `.inl` populating `CalibratedCombatModel`."""
    means, stds = standardizer
    assert len(means) == FEATURE_COUNT and len(stds) == FEATURE_COUNT

    zero_w = [0.0] * DESIGN_DIM
    zero_L = [0.0] * PACKED_CHOL_LEN

    def logistic_block(head_name: str) -> str:
        mdl: Optional[LaplaceLogisticModel] = full_models.get(head_name)
        if mdl is None:
            return (
                "    model." + head_name + ".fitted = false;\n"
                "    model." + head_name + ".temperature = 1.0f;\n"
                "    model." + head_name + ".l2_lambda = 1.0f;\n"
                "    model." + head_name + ".weights = {{\n" + format_cpp_array(zero_w) + "\n    }};\n"
                "    model." + head_name + ".cholesky_lower_packed = {{\n" + format_cpp_array(zero_L) + "\n    }};\n"
            )
        assert len(mdl.weights) == DESIGN_DIM
        assert len(mdl.cholesky_lower_packed) == PACKED_CHOL_LEN
        return (
            f"    model.{head_name}.fitted = true;\n"
            f"    model.{head_name}.temperature = {fmt_f32(mdl.temperature)};\n"
            f"    model.{head_name}.l2_lambda = {fmt_f32(mdl.l2_lambda)};\n"
            f"    model.{head_name}.weights = {{{{\n{format_cpp_array(mdl.weights)}\n    }}}};\n"
            f"    model.{head_name}.cholesky_lower_packed = {{{{\n{format_cpp_array(mdl.cholesky_lower_packed)}\n    }}}};\n"
        )

    def ridge_block(head_name: str) -> str:
        mdl: Optional[EmpiricalBayesRidgeModel] = full_models.get(head_name)
        if mdl is None:
            return (
                "    model." + head_name + ".fitted = false;\n"
                "    model." + head_name + ".noise_variance = 0.04f;\n"
                "    model." + head_name + ".alpha = 1.0f;\n"
                "    model." + head_name + ".beta = 25.0f;\n"
                "    model." + head_name + ".weights = {{\n" + format_cpp_array(zero_w) + "\n    }};\n"
                "    model." + head_name + ".cholesky_lower_packed = {{\n" + format_cpp_array(zero_L) + "\n    }};\n"
            )
        assert len(mdl.weights) == DESIGN_DIM
        assert len(mdl.cholesky_lower_packed) == PACKED_CHOL_LEN
        return (
            f"    model.{head_name}.fitted = true;\n"
            f"    model.{head_name}.noise_variance = {fmt_f32(mdl.noise_variance)};\n"
            f"    model.{head_name}.alpha = {fmt_f32(mdl.alpha)};\n"
            f"    model.{head_name}.beta = {fmt_f32(mdl.beta)};\n"
            f"    model.{head_name}.weights = {{{{\n{format_cpp_array(mdl.weights)}\n    }}}};\n"
            f"    model.{head_name}.cholesky_lower_packed = {{{{\n{format_cpp_array(mdl.cholesky_lower_packed)}\n    }}}};\n"
        )

    holdout = provenance.get("holdout_full_summary", {})
    lines = [
        "// AUTO-GENERATED by tools/calibrate_combat_model.py (Stanescu & Buro AIIDE 2013 + MacKay 1992).",
        "// DO NOT EDIT BY HAND. Re-generate from zero-leakage harvested TSV.",
        f"// Provenance: source={provenance.get('input_file', 'synthetic')} "
        f"total_rows={provenance.get('total_rows', 0)} "
        f"train_rows={provenance.get('train_rows', 0)} "
        f"val_rows={provenance.get('val_rows', 0)} "
        f"test_rows={provenance.get('test_rows', 0)}",
        f"// Seeds: train={provenance.get('train_seeds', [])} "
        f"val={provenance.get('val_seeds', [])} "
        f"test={provenance.get('test_seeds', [])}",
        f"// Holdout (bayesian_scsa_full): "
        f"siege_brier={holdout.get('siege_brier', 'N/A')} "
        f"hold_brier={holdout.get('hold_brier', 'N/A')} "
        f"own_loss_rmse={holdout.get('own_loss_rmse', 'N/A')} "
        f"foe_loss_rmse={holdout.get('foe_loss_rmse', 'N/A')} "
        f"withdraw_rmse={holdout.get('withdraw_rmse', 'N/A')}",
        "// Included inside populate_default_calibrated_combat_model(CalibratedCombatModel& model).",
        "{",
        "    model.schema_version = 1;",
        "    model.feature_mean = {{",
        format_cpp_array(means),
        "    }};",
        "    model.feature_std = {{",
        format_cpp_array(stds),
        "    }};",
        logistic_block("siege_capture").rstrip("\n"),
        logistic_block("front_hold").rstrip("\n"),
        ridge_block("friendly_attrition").rstrip("\n"),
        ridge_block("enemy_attrition").rstrip("\n"),
        ridge_block("withdrawal_survival").rstrip("\n"),
        "}",
        "",
    ]
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(lines), encoding="utf-8", newline="\n")


# ---------------------------------------------------------------------------
# Markdown Table Formatting & Report Generation
# ---------------------------------------------------------------------------

def _fmt_opt(v: Optional[float], digits: int = 4) -> str:
    if v is None:
        return "N/A"
    return f"{v:.{digits}f}"


def render_markdown_report(holdout_metrics: Dict[str, Any], lro_cv: Dict[str, Any]) -> str:
    lines: List[str] = []
    for title, block in (("Holdout Test (Zero-Leakage Seed Split)", holdout_metrics), ("5-Fold Leave-Region-Out CV (OOF)", lro_cv["aggregate"])):
        lines.append(f"### {title}")
        lines.append("")
        lines.append("#### Binary Heads (Brier / Murphy REL-RES-UNC / NLL / ECE10 / AUROC / Acc)")
        lines.append("| Head | Model | N | Brier | REL | RES | UNC | LogLoss | ECE10 | AUROC | Acc |")
        lines.append("|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|")
        for head_name, _, _ in BINARY_HEADS:
            for model_name in MODEL_SPECS:
                m = block.get(model_name, {}).get(head_name, {})
                if m.get("skipped") or m.get("n", 0) == 0:
                    lines.append(f"| {head_name} | {model_name} | {m.get('n', 0)} | - | - | - | - | - | - | - | - |")
                else:
                    lines.append(
                        f"| {head_name} | {model_name} | {m['n']} | "
                        f"{_fmt_opt(m['brier'])} | {_fmt_opt(m['brier_murphy_rel'])} | "
                        f"{_fmt_opt(m['brier_murphy_res'])} | {_fmt_opt(m['brier_murphy_unc'])} | "
                        f"{_fmt_opt(m['log_loss'])} | {_fmt_opt(m['ece_10bin'])} | "
                        f"{_fmt_opt(m['auroc'])} | {_fmt_opt(m['accuracy'])} |"
                    )
        lines.append("")
        lines.append("#### Continuous Heads (RMSE / MAE / R2 / 90% PI Coverage)")
        lines.append("| Head | Model | N | RMSE | MAE | R2 | PI90 Cov |")
        lines.append("|---|---|---:|---:|---:|---:|---:|")
        for head_name, _, _ in CONTINUOUS_HEADS:
            for model_name in MODEL_SPECS:
                m = block.get(model_name, {}).get(head_name, {})
                if m.get("skipped") or m.get("n", 0) == 0:
                    lines.append(f"| {head_name} | {model_name} | {m.get('n', 0)} | - | - | - | - |")
                else:
                    lines.append(
                        f"| {head_name} | {model_name} | {m['n']} | "
                        f"{_fmt_opt(m['rmse'])} | {_fmt_opt(m['mae'])} | "
                        f"{_fmt_opt(m['r2'])} | {_fmt_opt(m['pi90_coverage'])} |"
                    )
        lines.append("")
    return "\n".join(lines)


# ---------------------------------------------------------------------------
# Synthetic Self-Test Suite (End-to-End Verification)
# ---------------------------------------------------------------------------

def generate_synthetic_harvest_tsv(path: Path, n_seeds: int = 20, rows_per_seed: int = 45) -> None:
    rng = random.Random(18052013)
    # True underlying weights with strong SCSA features (f02..f17, f24..f25) + Lanchester f00
    w_cap = [0.0] * FEATURE_COUNT
    w_cap[0] = 1.45   # log_force_ratio
    w_cap[1] = 0.25   # force scale
    w_cap[2] = 0.85   # SCSA artillery breach ratio
    w_cap[3] = 0.65   # SCSA cavalry flank ratio
    w_cap[7] = -0.75  # SCSA river/fortification obstacle
    w_cap[13] = -0.55 # city wall level
    w_cap[14] = 0.60  # SCSA combined-arms synergy
    w_cap[21] = 0.50  # advance mission flag
    w_cap[24] = -0.45 # SCSA supply exhaustion

    w_hold = [0.0] * FEATURE_COUNT
    w_hold[0] = 1.25
    w_hold[4] = 0.70  # SCSA defender trench / entrenchment
    w_hold[8] = 0.65  # SCSA reserve readiness
    w_hold[13] = 0.75 # fortress defense
    w_hold[18] = 0.45 # supply health
    w_hold[22] = 0.45 # defend mission flag
    w_hold[25] = 0.50 # SCSA intel confidence

    w_own = [0.0] * FEATURE_COUNT
    w_own[0] = -0.14
    w_own[2] = -0.09  # artillery reduces friendly assault attrition
    w_own[7] = 0.08   # fortification increases friendly attrition
    w_own[14] = -0.07 # combined arms reduces attrition
    w_own[18] = -0.05 # good supply reduces attrition

    w_foe = [0.0] * FEATURE_COUNT
    w_foe[0] = 0.16
    w_foe[2] = 0.10
    w_foe[3] = 0.08
    w_foe[14] = 0.09
    w_foe[13] = -0.07

    w_wdr = [0.0] * FEATURE_COUNT
    w_wdr[0] = 0.08
    w_wdr[3] = 0.10   # cavalry screening helps withdrawal
    w_wdr[18] = 0.11  # supply route open
    w_wdr[23] = 0.06  # regroup/withdraw flag
    w_wdr[24] = -0.09 # isolation penalty

    header = [
        "scenario", "seed", "round", "horizon", "country", "region_group",
        "sector", "subfront_idx", "is_counterfactual", "action_type",
        "own_str_t0", "enemy_str_t0", "target_tile", "key_city_tile",
        *FEATURE_NAMES,
        "friendly_attrition_frac", "enemy_attrition_frac",
        "siege_capture_binary", "front_hold_binary",
        "withdrawal_survival_frac", "net_city_delta",
        "lanch_p_cap", "lanch_p_hold", "lanch_own_loss", "lanch_foe_loss",
    ]

    with path.open("w", encoding="utf-8", newline="") as fh:
        writer = csv.writer(fh, delimiter="\t")
        writer.writerow(header)
        for s_idx in range(n_seeds):
            seed = 1805 + s_idx
            for r_idx in range(rows_per_seed):
                region = DEFAULT_REGIONS[(s_idx + r_idx) % len(DEFAULT_REGIONS)]
                feats = [rng.gauss(0.0, 1.0) for _ in range(FEATURE_COUNT)]
                # Mission one-hot in f21, f22, f23
                mission_id = r_idx % 3
                feats[21] = 1.0 if mission_id == 0 else 0.0
                feats[22] = 1.0 if mission_id == 1 else 0.0
                feats[23] = 1.0 if mission_id == 2 else 0.0

                # True generative probabilities & continuous outcomes
                p_cap = sigmoid(-0.15 + dot(w_cap, feats))
                p_hold = sigmoid(0.25 + dot(w_hold, feats))
                y_cap = (1 if rng.random() < p_cap else 0) if mission_id != 2 else -1
                y_hold = (1 if rng.random() < p_hold else 0) if mission_id != 0 else -1

                own_loss = max(0.0, min(1.0, 0.34 + dot(w_own, feats) + rng.gauss(0.0, 0.06)))
                foe_loss = max(0.0, min(1.0, 0.36 + dot(w_foe, feats) + rng.gauss(0.0, 0.06)))
                wdr_surv = max(0.0, min(1.0, 0.68 + dot(w_wdr, feats) + rng.gauss(0.0, 0.05))) if mission_id == 2 else -1.0

                # Biased naive Lanchester baseline (only uses f00 with overconfident slope & systematic bias)
                lanch_p_cap = sigmoid(2.2 * feats[0] + 0.35)
                lanch_p_hold = sigmoid(2.0 * feats[0] - 0.25)
                lanch_own = max(0.0, min(1.0, 0.42 - 0.18 * feats[0]))
                lanch_foe = max(0.0, min(1.0, 0.28 + 0.18 * feats[0]))

                row = [
                    "world1805", seed, 2 + (r_idx % 20), 3, s_idx % 9, region,
                    r_idx % 12, 0, 0, ("advance", "defend", "withdraw")[mission_id],
                    round(1200.0 * math.exp(0.3 * feats[0]), 1), 1200.0,
                    1000 + r_idx, 1000 + r_idx,
                    *(f"{v:.6f}" for v in feats),
                    f"{own_loss:.6f}", f"{foe_loss:.6f}",
                    y_cap, y_hold,
                    f"{wdr_surv:.6f}" if wdr_surv >= 0.0 else "-1.0",
                    1 if y_cap == 1 else (-1 if y_hold == 0 else 0),
                    f"{lanch_p_cap:.6f}", f"{lanch_p_hold:.6f}",
                    f"{lanch_own:.6f}", f"{lanch_foe:.6f}",
                ]
                writer.writerow(row)


def run_self_test() -> int:
    print("=== Running tools/calibrate_combat_model.py --self-test ===")
    with tempfile.TemporaryDirectory(prefix="ew4_cal_selftest_") as tmpdir:
        tmp = Path(tmpdir)
        tsv_path = tmp / "synthetic_harvest.tsv"
        out_dir = tmp / "out"
        inl_path = tmp / "calibrated_combat_weights.inl"

        generate_synthetic_harvest_tsv(tsv_path, n_seeds=20, rows_per_seed=50)
        rows = load_harvest_tsv(tsv_path)
        assert len(rows) == 1000, f"Expected 1000 rows, got {len(rows)}"

        # 1. Verify zero-leakage seed split
        tr_s, va_s, te_s = split_seeds_zero_leakage(rows)
        assert set(tr_s).isdisjoint(va_s) and set(tr_s).isdisjoint(te_s) and set(va_s).isdisjoint(te_s)
        assert len(tr_s) + len(va_s) + len(te_s) == 20

        tr_rows = filter_rows_by_seeds(rows, tr_s)
        va_rows = filter_rows_by_seeds(rows, va_s)
        te_rows = filter_rows_by_seeds(rows, te_s)

        # 2. Verify full pipeline + LRO-CV
        holdout_metrics, full_models, standardizer = train_and_evaluate_split(tr_rows, va_rows, te_rows)
        lro_cv = run_lro_cv(rows)

        # 3. Verify IRLS convergence, Cholesky packing & exactness, MacKay moderation
        for head_name, _, _ in BINARY_HEADS:
            mdl: LaplaceLogisticModel = full_models[head_name]
            assert mdl.grad_inf_norm < 1e-10, f"{head_name} grad_inf_norm={mdl.grad_inf_norm} >= 1e-10"
            assert len(mdl.weights) == DESIGN_DIM
            assert len(mdl.cholesky_lower_packed) == PACKED_CHOL_LEN

            # Reconstruct L from packed and verify quadform == z^T (L L^T) z
            L_mat = [[0.0] * DESIGN_DIM for _ in range(DESIGN_DIM)]
            idx = 0
            for r in range(DESIGN_DIM):
                for c in range(r + 1):
                    L_mat[r][c] = mdl.cholesky_lower_packed[idx]
                    idx += 1
            z_probe = [1.0] + [0.3 * ((j % 5) - 2) for j in range(FEATURE_COUNT)]
            qf_packed = packed_cholesky_quadform(mdl.cholesky_lower_packed, z_probe)
            # Direct (L^T z)^T (L^T z)
            Lt_z = [sum(L_mat[r][c] * z_probe[r] for r in range(c, DESIGN_DIM)) for c in range(DESIGN_DIM)]
            qf_direct = sum(v * v for v in Lt_z)
            assert abs(qf_packed - qf_direct) < 1e-12, f"Cholesky quadform mismatch: {qf_packed} vs {qf_direct}"
            assert qf_packed > 0.0

            # MacKay probit moderation: high-norm out-of-distribution vector must be shrunk closer to 0.5 than MAP plug-in
            z_ood = [1.0] + [4.0] * FEATURE_COUNT
            mu_ood = dot(mdl.weights, z_ood)
            p_map = sigmoid(mu_ood / mdl.temperature)
            p_mackay = mdl.predict_proba([z_ood])[0]
            assert abs(p_mackay - 0.5) < abs(p_map - 0.5), (
                f"MacKay probit failed to moderate OOD confidence: p_mackay={p_mackay}, p_map={p_map}"
            )

        # 4. Verify Murphy Brier decomposition identity
        for head_name, _, _ in BINARY_HEADS:
            m = holdout_metrics["bayesian_scsa_full"][head_name]
            murphy_sum = m["brier_murphy_rel"] - m["brier_murphy_res"] + m["brier_murphy_unc"]
            assert abs(murphy_sum - m["brier_binned"]) < 1e-10, (
                f"Murphy decomposition mismatch: {murphy_sum} vs {m['brier_binned']}"
            )

        # 5. Verify Empirical Bayes ridge 90% PI coverage & dominance over baselines
        for head_name, _, _ in CONTINUOUS_HEADS:
            mdl_r: EmpiricalBayesRidgeModel = full_models[head_name]
            assert len(mdl_r.weights) == DESIGN_DIM
            assert len(mdl_r.cholesky_lower_packed) == PACKED_CHOL_LEN
            assert mdl_r.noise_variance > 0.0 and mdl_r.alpha > 0.0 and mdl_r.beta > 0.0
            m_full = holdout_metrics["bayesian_scsa_full"][head_name]
            m_lanch = holdout_metrics["lanchester_current"][head_name]
            m_nosc = holdout_metrics["bayesian_no_scsa"][head_name]
            assert 0.80 <= m_full["pi90_coverage"] <= 0.99, (
                f"{head_name} PI90 coverage out of expected range: {m_full['pi90_coverage']}"
            )
            assert m_full["rmse"] < m_lanch["rmse"], f"{head_name}: full RMSE not better than Lanchester"
            assert m_full["rmse"] < m_nosc["rmse"], f"{head_name}: full RMSE not better than no-SCSA"

        for head_name, _, _ in BINARY_HEADS:
            m_full = holdout_metrics["bayesian_scsa_full"][head_name]
            m_lanch = holdout_metrics["lanchester_current"][head_name]
            m_smooth = holdout_metrics["lanchester_smooth_baseline"][head_name]
            m_nosc = holdout_metrics["bayesian_no_scsa"][head_name]
            assert m_full["brier"] < m_lanch["brier"], f"{head_name}: full Brier not better than Lanchester"
            assert m_full["brier"] < m_smooth["brier"], f"{head_name}: full Brier not better than smooth baseline"
            assert m_full["brier"] < m_nosc["brier"], f"{head_name}: full Brier not better than no-SCSA"
            # LRO-CV check too
            lro_full = lro_cv["aggregate"]["bayesian_scsa_full"][head_name]
            lro_nosc = lro_cv["aggregate"]["bayesian_no_scsa"][head_name]
            assert lro_full["brier"] < lro_nosc["brier"], f"{head_name} LRO-CV: full not better than no-SCSA"

        # 6. Verify C++20 .inl emission
        provenance = {
            "input_file": str(tsv_path.name),
            "total_rows": len(rows),
            "train_rows": len(tr_rows),
            "val_rows": len(va_rows),
            "test_rows": len(te_rows),
            "train_seeds": tr_s,
            "val_seeds": va_s,
            "test_seeds": te_s,
            "holdout_full_summary": {
                "siege_brier": _fmt_opt(holdout_metrics["bayesian_scsa_full"]["siege_capture"]["brier"]),
                "hold_brier": _fmt_opt(holdout_metrics["bayesian_scsa_full"]["front_hold"]["brier"]),
                "own_loss_rmse": _fmt_opt(holdout_metrics["bayesian_scsa_full"]["friendly_attrition"]["rmse"]),
                "foe_loss_rmse": _fmt_opt(holdout_metrics["bayesian_scsa_full"]["enemy_attrition"]["rmse"]),
                "withdraw_rmse": _fmt_opt(holdout_metrics["bayesian_scsa_full"]["withdrawal_survival"]["rmse"]),
            },
        }
        emit_cpp_inl(inl_path, standardizer, full_models, provenance)
        inl_text = inl_path.read_text(encoding="utf-8")
        assert "model.schema_version = 1;" in inl_text
        assert inl_text.count(".cholesky_lower_packed = {{") == 5
        import re
        assert re.search(r"\b(?:nan|inf)\b", inl_text, re.IGNORECASE) is None, "Found NaN/Inf literal in emitted .inl"
        # Verify every numeric literal in array bodies has explicit 'f' float32 suffix
        body_lines = [ln for ln in inl_text.splitlines() if ln.startswith("        ")]
        assert len(body_lines) > 100
        for ln in body_lines:
            for tok in ln.replace(",", " ").split():
                assert tok.endswith("f"), f"Non-float32 literal in .inl: {tok}"

        # Also save JSON report to verify clean serialization
        out_dir.mkdir(parents=True, exist_ok=True)
        report = {
            "provenance": provenance,
            "holdout_metrics": holdout_metrics,
            "lro_cv": lro_cv,
        }
        (out_dir / "calibration_report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")

        print(render_markdown_report(holdout_metrics, lro_cv))
        print(
            f"[PASS] calibrate_combat_model.py self-test: "
            f"siege_brier={holdout_metrics['bayesian_scsa_full']['siege_capture']['brier']:.4f} "
            f"(vs lanch {holdout_metrics['lanchester_current']['siege_capture']['brier']:.4f}), "
            f"hold_brier={holdout_metrics['bayesian_scsa_full']['front_hold']['brier']:.4f} "
            f"(vs lanch {holdout_metrics['lanchester_current']['front_hold']['brier']:.4f}), "
            f"own_rmse={holdout_metrics['bayesian_scsa_full']['friendly_attrition']['rmse']:.4f} "
            f"(PI90={holdout_metrics['bayesian_scsa_full']['friendly_attrition']['pi90_coverage']:.3f}), "
            f"cpp_inl_bytes={len(inl_text)}"
        )
    return 0


def parse_seed_list(raw: Optional[str]) -> Optional[List[int]]:
    if raw is None:
        return None
    return [int(tok.strip()) for tok in raw.split(",") if tok.strip()]


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Offline Bayesian combat/siege/withdrawal calibration & C++20 codegen")
    parser.add_argument("--self-test", action="store_true", help="Run synthetic end-to-end validation suite")
    parser.add_argument("--input", type=Path, help="Input harvest TSV produced by ew4-playthrough.exe")
    parser.add_argument("--output-dir", type=Path, help="Output directory for calibration_report.json and artifacts")
    parser.add_argument("--emit-cpp-inl", type=Path, help="Optional output path for C++20 calibrated_combat_weights.inl")
    parser.add_argument("--train-seeds", type=str, default=None, help="Explicit comma-separated train seeds")
    parser.add_argument("--val-seeds", type=str, default=None, help="Explicit comma-separated validation seeds")
    parser.add_argument("--test-seeds", type=str, default=None, help="Explicit comma-separated holdout test seeds")
    parser.add_argument(
        "--lambda-grid",
        type=str,
        default=",".join(str(x) for x in DEFAULT_LAMBDA_GRID),
        help="Comma-separated L2 regularization sweep grid",
    )
    parser.add_argument("--temp-ece-threshold", type=float, default=0.02, help="Val ECE threshold for temperature scaling")
    parser.add_argument("--min-rows-per-head", type=int, default=20, help="Minimum training rows required to fit a head")
    args = parser.parse_args(argv)

    if args.self_test:
        return run_self_test()

    if not args.input or not args.output_dir:
        parser.error("--input and --output-dir are required unless --self-test is set")

    lambda_grid = [float(x.strip()) for x in args.lambda_grid.split(",") if x.strip()]
    rows = load_harvest_tsv(args.input)
    tr_s, va_s, te_s = split_seeds_zero_leakage(
        rows,
        train_seeds=parse_seed_list(args.train_seeds),
        val_seeds=parse_seed_list(args.val_seeds),
        test_seeds=parse_seed_list(args.test_seeds),
    )
    tr_rows = filter_rows_by_seeds(rows, tr_s)
    va_rows = filter_rows_by_seeds(rows, va_s)
    te_rows = filter_rows_by_seeds(rows, te_s)

    holdout_metrics, full_models, standardizer = train_and_evaluate_split(
        tr_rows,
        va_rows,
        te_rows,
        lambda_grid=lambda_grid,
        temp_ece_threshold=args.temp_ece_threshold,
        min_rows_per_head=args.min_rows_per_head,
    )
    lro_cv = run_lro_cv(
        rows,
        lambda_grid=lambda_grid,
        temp_ece_threshold=args.temp_ece_threshold,
        min_rows_per_head=args.min_rows_per_head,
    )

    def _head_metric(head: str, key: str) -> str:
        m = holdout_metrics.get("bayesian_scsa_full", {}).get(head, {})
        return _fmt_opt(m.get(key))

    provenance = {
        "input_file": str(args.input),
        "total_rows": len(rows),
        "train_rows": len(tr_rows),
        "val_rows": len(va_rows),
        "test_rows": len(te_rows),
        "train_seeds": tr_s,
        "val_seeds": va_s,
        "test_seeds": te_s,
        "lambda_grid": lambda_grid,
        "temp_ece_threshold": args.temp_ece_threshold,
        "holdout_full_summary": {
            "siege_brier": _head_metric("siege_capture", "brier"),
            "hold_brier": _head_metric("front_hold", "brier"),
            "own_loss_rmse": _head_metric("friendly_attrition", "rmse"),
            "foe_loss_rmse": _head_metric("enemy_attrition", "rmse"),
            "withdraw_rmse": _head_metric("withdrawal_survival", "rmse"),
        },
    }

    args.output_dir.mkdir(parents=True, exist_ok=True)
    report = {
        "provenance": provenance,
        "holdout_metrics": holdout_metrics,
        "lro_cv": lro_cv,
    }
    (args.output_dir / "calibration_report.json").write_text(
        json.dumps(report, indent=2, ensure_ascii=False), encoding="utf-8"
    )

    model_json = {
        "schema_version": 1,
        "feature_names": list(FEATURE_NAMES),
        "feature_mean": standardizer[0],
        "feature_std": standardizer[1],
        "heads": {},
    }
    for h_name, mdl in full_models.items():
        if isinstance(mdl, LaplaceLogisticModel):
            model_json["heads"][h_name] = {
                "type": "laplace_logistic",
                "weights": mdl.weights,
                "cholesky_lower_packed": mdl.cholesky_lower_packed,
                "l2_lambda": mdl.l2_lambda,
                "temperature": mdl.temperature,
                "grad_inf_norm": mdl.grad_inf_norm,
                "train_n": mdl.train_n,
            }
        elif isinstance(mdl, EmpiricalBayesRidgeModel):
            model_json["heads"][h_name] = {
                "type": "empirical_bayes_ridge",
                "weights": mdl.weights,
                "cholesky_lower_packed": mdl.cholesky_lower_packed,
                "alpha": mdl.alpha,
                "beta": mdl.beta,
                "noise_variance": mdl.noise_variance,
                "gamma_effective": mdl.gamma_effective,
                "log_evidence": mdl.log_evidence,
                "train_n": mdl.train_n,
            }
    (args.output_dir / "calibrated_model.json").write_text(
        json.dumps(model_json, indent=2), encoding="utf-8"
    )

    md = render_markdown_report(holdout_metrics, lro_cv)
    (args.output_dir / "calibration_report.md").write_text(md, encoding="utf-8")
    print(md)

    if args.emit_cpp_inl:
        emit_cpp_inl(args.emit_cpp_inl, standardizer, full_models, provenance)
        print(f"Emitted C++20 weights: {args.emit_cpp_inl}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
