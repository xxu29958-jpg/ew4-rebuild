"""Combat calibration features, design matrices, fitted model heads and evaluation metrics."""
from __future__ import annotations
import csv
import math
import random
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
