"""Finite-population fixation, stationary distributions, response graphs and bootstrap estimates."""
from __future__ import annotations
import itertools
import math
import random
from typing import Any, Dict, List, Optional, Sequence, Tuple

DEFAULT_ALPHAS: Tuple[float, ...] = (0.05, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 25.0, 50.0, 100.0, 500.0)


# ---------------------------------------------------------------------------
# 1. Exact Overflow-Safe Fixation Probabilities (Omidshafiei et al. 2019)
# ---------------------------------------------------------------------------

def fixation_prob_multipop(delta: float, alpha: float, m: int = 50) -> float:
    """Overflow-safe closed-form multi-population Fermi-Dirac fixation probability.

    rho(delta, alpha, m) = (1 - exp(-alpha * delta)) / (1 - exp(-m * alpha * delta))
    Uses 2nd-order Taylor expansion for |x| < 1e-8 and strictly negative-exponent
    branches for x > 0 and x < 0 so it never yields NaN/inf even at alpha = 1e4.
    """
    if m <= 1:
        return 1.0
    x = float(alpha) * float(delta)
    if not math.isfinite(x):
        if math.isnan(x):
            raise ValueError("NaN encountered in fixation_prob_multipop")
        return 1.0 if x > 0.0 else 0.0

    if abs(x) < 1e-8:
        # Exact 2nd-order Taylor: (1/m) * (1 + ((m-1)/2) x + ((m-1)(m-2)/12) x^2)
        val = (1.0 / m) * (1.0 + 0.5 * (m - 1) * x + ((m - 1) * (m - 2) / 12.0) * x * x)
        return max(0.0, min(1.0, val))

    if x > 0.0:
        num = -math.expm1(-x)
        mx = m * x
        den = 1.0 if mx > 700.0 else -math.expm1(-mx)
        return max(0.0, min(1.0, num / den))

    # x < 0: set y = -x > 0, multiply numerator and denominator by exp(-m * y)
    y = -x
    if (m - 1) * y > 745.0:
        return 0.0
    num = -math.expm1(-y)
    my = m * y
    den = 1.0 if my > 700.0 else -math.expm1(-my)
    val = math.exp(-(m - 1) * y) * (num / den)
    return max(0.0, min(1.0, val))


def _singlepop_cum_payoff_diffs(M: Sequence[Sequence[float]], sigma: int, tau: int, m: int) -> List[float]:
    """Return cumulative finite-population payoff gains G_l = sum_{k=1..l} (f_tau(k) - f_sigma(k)) for l=0..m-1."""
    if m <= 1:
        return [0.0]
    m_tt = float(M[tau][tau])
    m_ts = float(M[tau][sigma])
    m_st = float(M[sigma][tau])
    m_ss = float(M[sigma][sigma])
    inv_m1 = 1.0 / (m - 1)
    gains = [0.0] * m
    acc = 0.0
    for k in range(1, m):
        f_tau = ((k - 1) * m_tt + (m - k) * m_ts) * inv_m1
        f_sig = (k * m_st + (m - k - 1) * m_ss) * inv_m1
        acc += (f_tau - f_sig)
        gains[k] = acc
    return gains


def fixation_prob_singlepop(
    M: Sequence[Sequence[float]],
    sigma: int,
    tau: int,
    alpha: float,
    m: int = 50,
) -> float:
    """Overflow-safe shifted log-sum-exp single-population fixation probability."""
    if sigma == tau or m <= 1:
        return 1.0 / max(1, m)
    gains = _singlepop_cum_payoff_diffs(M, sigma, tau, m)
    # Exponents S_l = -alpha * G_l for l = 0..m-1
    exps = [-float(alpha) * g for g in gains]
    s_max = max(exps)
    if s_max > 745.0:
        # Check if all terms are dwarfed by s_max -> rho = exp(-s_max - log(...)) underflows cleanly to 0.0
        log_denom = s_max + math.log(sum(math.exp(e - s_max) for e in exps if (e - s_max) > -745.0))
        if log_denom > 745.0:
            return 0.0
        return math.exp(-log_denom)
    log_denom = s_max + math.log(sum(math.exp(e - s_max) for e in exps if (e - s_max) > -745.0))
    return max(0.0, min(1.0, math.exp(-log_denom)))


# ---------------------------------------------------------------------------
# 2. Pure-Python Stationary Distribution Solvers (Direct + Sparse Power Iter)
# ---------------------------------------------------------------------------

def _gaussian_solve(A_in: Sequence[Sequence[float]], b_in: Sequence[float]) -> Optional[List[float]]:
    """Solve dense linear system A x = b with partial pivoting. Returns None if singular."""
    n = len(b_in)
    A = [list(row) for row in A_in]
    b = list(b_in)
    for col in range(n):
        piv = col
        max_val = abs(A[col][col])
        for r in range(col + 1, n):
            v = abs(A[r][col])
            if v > max_val:
                max_val = v
                piv = r
        if max_val < 1e-14:
            return None
        if piv != col:
            A[col], A[piv] = A[piv], A[col]
            b[col], b[piv] = b[piv], b[col]
        diag = A[col][col]
        row_c = A[col]
        for r in range(col + 1, n):
            factor = A[r][col] / diag
            if factor == 0.0:
                continue
            row_r = A[r]
            row_r[col] = 0.0
            for k in range(col + 1, n):
                row_r[k] -= factor * row_c[k]
            b[r] -= factor * b[col]

    x = [0.0] * n
    for i in range(n - 1, -1, -1):
        s = b[i]
        row_i = A[i]
        for k in range(i + 1, n):
            s -= row_i[k] * x[k]
        x[i] = s / row_i[i]
    return x


def _matvec_left_dense(pi: Sequence[float], C: Sequence[Sequence[float]]) -> List[float]:
    n = len(pi)
    out = [0.0] * n
    for i in range(n):
        p_i = pi[i]
        if p_i == 0.0:
            continue
        row = C[i]
        for j in range(n):
            out[j] += p_i * row[j]
    return out


def _matvec_left_sparse(pi: Sequence[float], adj: Sequence[Sequence[Tuple[int, float]]]) -> List[float]:
    n = len(pi)
    out = [0.0] * n
    for i, p_i in enumerate(pi):
        if p_i == 0.0:
            continue
        for j, prob in adj[i]:
            out[j] += p_i * prob
    return out


def _l1_diff(a: Sequence[float], b: Sequence[float]) -> float:
    return sum(abs(x - y) for x, y in zip(a, b))


def _normalize_nonneg(vec: Sequence[float]) -> List[float]:
    clipped = [max(0.0, float(v)) for v in vec]
    s = sum(clipped)
    if s <= 0.0:
        n = len(clipped)
        return [1.0 / n] * n
    return [v / s for v in clipped]


def solve_stationary_dense(C: Sequence[Sequence[float]], tol: float = 1e-11) -> Tuple[List[float], float]:
    """Solve pi^T C = pi^T, sum(pi)=1 accurately via direct linear solve + lazy power polish."""
    n = len(C)
    if n == 1:
        return [1.0], 0.0

    # Build (C^T - I) with row n-1 replaced by sum(pi) = 1
    A = [[C[j][i] - (1.0 if i == j else 0.0) for j in range(n)] for i in range(n)]
    b = [0.0] * n
    A[n - 1] = [1.0] * n
    b[n - 1] = 1.0

    pi = _gaussian_solve(A, b)
    if pi is not None and all(math.isfinite(v) for v in pi) and min(pi) > -1e-7:
        pi = _normalize_nonneg(pi)
    else:
        # Degenerate / numerically reducible Markov chain fallback: start uniform
        pi = [1.0 / n] * n

    # Polish using lazy Markov iteration pi <- 0.5*pi + 0.5*(pi C) (aperiodic, same stationary dist)
    res = _l1_diff(_matvec_left_dense(pi, C), pi)
    if res >= tol:
        for _ in range(20000):
            nxt = _matvec_left_dense(pi, C)
            res = _l1_diff(nxt, pi)
            if res < tol:
                pi = _normalize_nonneg(nxt)
                res = _l1_diff(_matvec_left_dense(pi, C), pi)
                break
            pi = _normalize_nonneg([0.5 * (a + b_val) for a, b_val in zip(pi, nxt)])
    return pi, res


def solve_stationary_sparse(
    adj: Sequence[Sequence[Tuple[int, float]]],
    tol: float = 1e-11,
    max_iter: int = 40000,
) -> Tuple[List[float], float]:
    """Sparse lazy power-iteration solver for |S| > 1024."""
    n = len(adj)
    if n == 1:
        return [1.0], 0.0
    pi = [1.0 / n] * n
    res = float("inf")
    for _ in range(max_iter):
        nxt = _matvec_left_sparse(pi, adj)
        res = _l1_diff(nxt, pi)
        if res < tol:
            pi = _normalize_nonneg(nxt)
            res = _l1_diff(_matvec_left_sparse(pi, adj), pi)
            break
        pi = _normalize_nonneg([0.5 * (a + b_val) for a, b_val in zip(pi, nxt)])
    return pi, res


def effective_strategy_diversity(pi: Sequence[float]) -> float:
    """N_eff = exp(-sum_{pi_i > 0} pi_i * ln(pi_i))."""
    ent = 0.0
    for p in pi:
        if p > 1e-15:
            ent -= p * math.log(p)
    return math.exp(ent)


# ---------------------------------------------------------------------------
# 3. Single-Pop & Multi-Pop alpha-Rank + Sweep + Kendall Tau Stability
# ---------------------------------------------------------------------------

def alpha_rank_singlepop(M: Sequence[Sequence[float]], alpha: float, m: int = 50) -> Dict[str, Any]:
    """Exact single-population alpha-Rank over S x S payoff matrix M."""
    s_cnt = len(M)
    if s_cnt == 0:
        raise ValueError("Empty payoff matrix")
    if s_cnt == 1:
        return {"pi": [1.0], "marginals": [[1.0]], "n_eff": 1.0, "l1_residual": 0.0, "alpha": alpha, "m": m}

    eta = 1.0 / (s_cnt - 1)
    if s_cnt <= 1024:
        C = [[0.0] * s_cnt for _ in range(s_cnt)]
        for i in range(s_cnt):
            off_sum = 0.0
            for j in range(s_cnt):
                if i == j:
                    continue
                p_ij = eta * fixation_prob_singlepop(M, i, j, alpha, m)
                C[i][j] = p_ij
                off_sum += p_ij
            C[i][i] = max(0.0, 1.0 - off_sum)
        pi, res = solve_stationary_dense(C)
    else:
        adj: List[List[Tuple[int, float]]] = [[] for _ in range(s_cnt)]
        for i in range(s_cnt):
            off_sum = 0.0
            for j in range(s_cnt):
                if i == j:
                    continue
                p_ij = eta * fixation_prob_singlepop(M, i, j, alpha, m)
                if p_ij > 0.0:
                    adj[i].append((j, p_ij))
                    off_sum += p_ij
            adj[i].append((i, max(0.0, 1.0 - off_sum)))
        pi, res = solve_stationary_sparse(adj)

    return {
        "pi": pi,
        "marginals": [list(pi)],
        "n_eff": effective_strategy_diversity(pi),
        "marginal_n_eff": [effective_strategy_diversity(pi)],
        "l1_residual": res,
        "alpha": float(alpha),
        "m": int(m),
    }


def _tensor_shape(tensor: Any) -> Tuple[int, ...]:
    shape: List[int] = []
    cur = tensor
    while isinstance(cur, (list, tuple)):
        shape.append(len(cur))
        cur = cur[0] if cur else None
    return tuple(shape)


def _tensor_get(tensor: Any, idx: Sequence[int]) -> float:
    cur = tensor
    for i in idx:
        cur = cur[i]
    return float(cur)


def alpha_rank_multipop(
    payoff_tensors: Sequence[Any],
    alpha: float,
    m: int = 50,
) -> Dict[str, Any]:
    """Exact multi-population alpha-Rank for K populations with payoff_tensors[k][s_0]...[s_{K-1}]."""
    k_pops = len(payoff_tensors)
    if k_pops == 0:
        raise ValueError("Empty payoff_tensors")
    shape = _tensor_shape(payoff_tensors[0])
    if len(shape) != k_pops:
        raise ValueError(f"Expected {k_pops}-dimensional payoff tensors, got shape {shape}")
    for t in payoff_tensors:
        if _tensor_shape(t) != shape:
            raise ValueError("All population payoff tensors must have identical shape")

    profiles = list(itertools.product(*(range(s) for s in shape)))
    n_states = len(profiles)
    idx_of = {prof: i for i, prof in enumerate(profiles)}
    denom_moves = sum(s - 1 for s in shape)
    if n_states == 1 or denom_moves == 0:
        return {
            "pi": [1.0],
            "profiles": profiles,
            "marginals": [[1.0] * s for s in shape],
            "n_eff": 1.0,
            "marginal_n_eff": [1.0] * k_pops,
            "l1_residual": 0.0,
            "alpha": float(alpha),
            "m": int(m),
        }

    eta = 1.0 / denom_moves
    if n_states <= 1024:
        C = [[0.0] * n_states for _ in range(n_states)]
        for i, prof in enumerate(profiles):
            off_sum = 0.0
            for k in range(k_pops):
                cur_pay = _tensor_get(payoff_tensors[k], prof)
                for alt in range(shape[k]):
                    if alt == prof[k]:
                        continue
                    nxt = list(prof)
                    nxt[k] = alt
                    nxt_t = tuple(nxt)
                    delta = _tensor_get(payoff_tensors[k], nxt_t) - cur_pay
                    p_tr = eta * fixation_prob_multipop(delta, alpha, m)
                    j = idx_of[nxt_t]
                    C[i][j] = p_tr
                    off_sum += p_tr
            C[i][i] = max(0.0, 1.0 - off_sum)
        pi, res = solve_stationary_dense(C)
    else:
        adj: List[List[Tuple[int, float]]] = [[] for _ in range(n_states)]
        for i, prof in enumerate(profiles):
            off_sum = 0.0
            for k in range(k_pops):
                cur_pay = _tensor_get(payoff_tensors[k], prof)
                for alt in range(shape[k]):
                    if alt == prof[k]:
                        continue
                    nxt = list(prof)
                    nxt[k] = alt
                    nxt_t = tuple(nxt)
                    delta = _tensor_get(payoff_tensors[k], nxt_t) - cur_pay
                    p_tr = eta * fixation_prob_multipop(delta, alpha, m)
                    if p_tr > 0.0:
                        adj[i].append((idx_of[nxt_t], p_tr))
                        off_sum += p_tr
            adj[i].append((i, max(0.0, 1.0 - off_sum)))
        pi, res = solve_stationary_sparse(adj)

    marginals = [[0.0] * s for s in shape]
    for p_val, prof in zip(pi, profiles):
        for k, strat in enumerate(prof):
            marginals[k][strat] += p_val
    marginals = [_normalize_nonneg(marg) for marg in marginals]

    return {
        "pi": pi,
        "profiles": [list(p) for p in profiles],
        "marginals": marginals,
        "n_eff": effective_strategy_diversity(pi),
        "marginal_n_eff": [effective_strategy_diversity(marg) for marg in marginals],
        "l1_residual": res,
        "alpha": float(alpha),
        "m": int(m),
    }


def kendall_tau_b(a: Sequence[float], b: Sequence[float], tie_tol: float = 1e-9) -> float:
    """Tie-aware Kendall's tau-b rank correlation between two score vectors."""
    n = len(a)
    if n < 2:
        return 1.0
    conc = disc = ties_a = ties_b = 0
    for i in range(n):
        for j in range(i + 1, n):
            da = a[i] - a[j]
            db = b[i] - b[j]
            ta = abs(da) <= tie_tol
            tb = abs(db) <= tie_tol
            if ta and tb:
                continue
            if ta:
                ties_a += 1
            elif tb:
                ties_b += 1
            elif (da > 0.0 and db > 0.0) or (da < 0.0 and db < 0.0):
                conc += 1
            else:
                disc += 1
    denom = math.sqrt((conc + disc + ties_a) * (conc + disc + ties_b))
    if denom == 0.0:
        return 1.0  # Both vectors are completely tied / uniform
    return (conc - disc) / denom


def alpha_sweep(
    payoffs: Any,
    alphas: Sequence[float] = DEFAULT_ALPHAS,
    multipop: bool = False,
    m: int = 50,
) -> Dict[str, Any]:
    """Sweep alpha values and compute full curve + adjacent Kendall tau stability."""
    curve: List[Dict[str, Any]] = []
    for a in alphas:
        res = alpha_rank_multipop(payoffs, a, m=m) if multipop else alpha_rank_singlepop(payoffs, a, m=m)
        curve.append(res)

    adj_kendall: List[Dict[str, Any]] = []
    for i in range(len(curve) - 1):
        prev_m = curve[i]["marginals"]
        curr_m = curve[i + 1]["marginals"]
        taus = [kendall_tau_b(pm, cm) for pm, cm in zip(prev_m, curr_m)]
        adj_kendall.append({
            "alpha_from": curve[i]["alpha"],
            "alpha_to": curve[i + 1]["alpha"],
            "per_pop_tau": taus,
            "mean_tau": sum(taus) / len(taus),
        })
    return {"alphas": list(alphas), "curve": curve, "adjacent_kendall_tau": adj_kendall}


# ---------------------------------------------------------------------------
# 4. Exact alpha -> infinity Better-Response Graph & Tarjan Sink-SCCs
# ---------------------------------------------------------------------------

def _tarjan_sccs_iterative(n: int, adj: Sequence[Sequence[int]]) -> List[List[int]]:
    """Iterative Tarjan's strongly connected components algorithm."""
    index_counter = 0
    indices = [-1] * n
    lowlink = [0] * n
    on_stack = [False] * n
    stack: List[int] = []
    sccs: List[List[int]] = []

    for start in range(n):
        if indices[start] != -1:
            continue
        call_stack: List[Tuple[int, int]] = [(start, 0)]
        indices[start] = lowlink[start] = index_counter
        index_counter += 1
        stack.append(start)
        on_stack[start] = True

        while call_stack:
            v, edge_i = call_stack[-1]
            nbrs = adj[v]
            if edge_i < len(nbrs):
                call_stack[-1] = (v, edge_i + 1)
                w = nbrs[edge_i]
                if indices[w] == -1:
                    indices[w] = lowlink[w] = index_counter
                    index_counter += 1
                    stack.append(w)
                    on_stack[w] = True
                    call_stack.append((w, 0))
                elif on_stack[w]:
                    if indices[w] < lowlink[v]:
                        lowlink[v] = indices[w]
            else:
                call_stack.pop()
                if call_stack:
                    parent = call_stack[-1][0]
                    if lowlink[v] < lowlink[parent]:
                        lowlink[parent] = lowlink[v]
                if lowlink[v] == indices[v]:
                    comp: List[int] = []
                    while True:
                        w = stack.pop()
                        on_stack[w] = False
                        comp.append(w)
                        if w == v:
                            break
                    comp.sort()
                    sccs.append(comp)
    return sccs


def tarjan_sink_sccs(
    payoffs: Any,
    multipop: bool = False,
    eps_tol: float = 1e-9,
    m: int = 50,
) -> Dict[str, Any]:
    """Exact alpha -> infinity better-response graph + Tarjan Sink-SCC classification."""
    if not multipop:
        n = len(payoffs)
        labels: List[Any] = list(range(n))
        adj: List[List[int]] = [[] for _ in range(n)]
        for sig in range(n):
            for tau in range(n):
                if sig == tau:
                    continue
                gains = _singlepop_cum_payoff_diffs(payoffs, sig, tau, m)
                # Edge exists iff lim_{alpha->inf} rho(sig->tau) > 0, i.e., all partial cumulative gains >= -eps_tol
                if min(gains[1:]) >= -eps_tol:
                    adj[sig].append(tau)
    else:
        k_pops = len(payoffs)
        shape = _tensor_shape(payoffs[0])
        profiles = list(itertools.product(*(range(s) for s in shape)))
        n = len(profiles)
        labels = [list(p) for p in profiles]
        idx_of = {prof: i for i, prof in enumerate(profiles)}
        adj = [[] for _ in range(n)]
        for i, prof in enumerate(profiles):
            for k in range(k_pops):
                cur_pay = _tensor_get(payoffs[k], prof)
                for alt in range(shape[k]):
                    if alt == prof[k]:
                        continue
                    nxt = list(prof)
                    nxt[k] = alt
                    nxt_t = tuple(nxt)
                    delta = _tensor_get(payoffs[k], nxt_t) - cur_pay
                    if delta >= -eps_tol:
                        adj[i].append(idx_of[nxt_t])

    sccs = _tarjan_sccs_iterative(n, adj)
    comp_of = [0] * n
    for cid, comp in enumerate(sccs):
        for node in comp:
            comp_of[node] = cid

    sink_sccs: List[Dict[str, Any]] = []
    for cid, comp in enumerate(sccs):
        has_out = False
        for node in comp:
            for w in adj[node]:
                if comp_of[w] != cid:
                    has_out = True
                    break
            if has_out:
                break
        if not has_out:
            sz = len(comp)
            if sz == 1:
                kind = "singleton_pure_nash_dominance"
            elif sz == 2:
                kind = "dyadic_cycle_or_tie"
            else:
                kind = "evolutionary_cycle"
            sink_sccs.append({
                "nodes": comp,
                "labels": [labels[u] for u in comp],
                "size": sz,
                "classification": kind,
            })

    sink_sccs.sort(key=lambda item: (-item["size"], item["nodes"][0]))
    return {
        "n_states": n,
        "all_scc_count": len(sccs),
        "sink_sccs": sink_sccs,
        "has_cycle_sink": any(s["size"] >= 3 for s in sink_sccs),
        "has_singleton_dominance": len(sink_sccs) == 1 and sink_sccs[0]["size"] == 1,
    }


# ---------------------------------------------------------------------------
# 5. Exact Combinatorial Hodge Decomposition & Non-Transitivity Index (NTI)
# ---------------------------------------------------------------------------

def hodge_non_transitivity_index(M: Sequence[Sequence[float]]) -> Dict[str, Any]:
    """Exact skew-symmetric combinatorial Hodge decomposition on complete graph K_S."""
    n = len(M)
    if n == 0:
        raise ValueError("Empty payoff matrix")
    A = [[0.5 * (float(M[i][j]) - float(M[j][i])) for j in range(n)] for i in range(n)]
    # Least-squares transitive ratings r_i (zero-mean) on complete graph
    ratings = [sum(A[i]) / n for i in range(n)]

    norm_a2 = 0.0
    norm_t2 = 0.0
    norm_c2 = 0.0
    for i in range(n):
        for j in range(n):
            a_ij = A[i][j]
            t_ij = ratings[i] - ratings[j]
            c_ij = a_ij - t_ij
            norm_a2 += a_ij * a_ij
            norm_t2 += t_ij * t_ij
            norm_c2 += c_ij * c_ij

    norm_a = math.sqrt(norm_a2)
    norm_t = math.sqrt(norm_t2)
    norm_c = math.sqrt(norm_c2)
    nti = (norm_c / norm_a) if norm_a > 1e-15 else 0.0
    nti_energy = (norm_c2 / norm_a2) if norm_a2 > 1e-30 else 0.0

    return {
        "nti": max(0.0, min(1.0, nti)),
        "nti_energy": max(0.0, min(1.0, nti_energy)),
        "ratings": ratings,
        "skew_norm": norm_a,
        "transitive_norm": norm_t,
        "cyclic_norm": norm_c,
    }


# ---------------------------------------------------------------------------
# 6. Bootstrap Confidence Intervals over Per-Seed Payoff Matrices / Tensors
# ---------------------------------------------------------------------------

def _avg_nested(items: Sequence[Any]) -> Any:
    first = items[0]
    if isinstance(first, (list, tuple)):
        return [_avg_nested([it[i] for it in items]) for i in range(len(first))]
    return sum(float(it) for it in items) / len(items)


def _percentile(sorted_vals: Sequence[float], q: float) -> float:
    if not sorted_vals:
        return 0.0
    if len(sorted_vals) == 1:
        return float(sorted_vals[0])
    pos = q * (len(sorted_vals) - 1)
    lo = int(math.floor(pos))
    hi = min(len(sorted_vals) - 1, lo + 1)
    frac = pos - lo
    return sorted_vals[lo] * (1.0 - frac) + sorted_vals[hi] * frac


def bootstrap_alpha_rank(
    per_seed_tensors: Sequence[Any],
    alpha: float,
    m: int = 50,
    n_boot: int = 300,
    seed: int = 1805,
    multipop: bool = False,
) -> Dict[str, Any]:
    """Bootstrap 95% CIs on alpha-Rank pi, NTI (singlepop), and Sink-SCC membership."""
    k_seeds = len(per_seed_tensors)
    if k_seeds == 0:
        raise ValueError("per_seed_tensors cannot be empty")
    rng = random.Random(seed)

    pi_samples: List[List[float]] = []
    nti_samples: List[float] = []
    sink_counts: Optional[List[int]] = None

    for _ in range(n_boot):
        draw = [per_seed_tensors[rng.randrange(k_seeds)] for _ in range(k_seeds)]
        mean_payoff = _avg_nested(draw)
        ar = alpha_rank_multipop(mean_payoff, alpha, m=m) if multipop else alpha_rank_singlepop(mean_payoff, alpha, m=m)
        pi_samples.append(ar["pi"])
        if not multipop:
            nti_samples.append(hodge_non_transitivity_index(mean_payoff)["nti"])
        scc = tarjan_sink_sccs(mean_payoff, multipop=multipop, m=m)
        if sink_counts is None:
            sink_counts = [0] * scc["n_states"]
        for comp in scc["sink_sccs"]:
            for node in comp["nodes"]:
                sink_counts[node] += 1

    n_states = len(pi_samples[0])
    pi_summary: List[Dict[str, float]] = []
    for i in range(n_states):
        col = sorted(sample[i] for sample in pi_samples)
        mean_v = sum(col) / len(col)
        pi_summary.append({
            "mean": mean_v,
            "ci95_lo": _percentile(col, 0.025),
            "ci95_hi": _percentile(col, 0.975),
            "sink_scc_prob": (sink_counts[i] / n_boot) if sink_counts else 0.0,
        })

    out: Dict[str, Any] = {
        "n_seeds": k_seeds,
        "n_boot": n_boot,
        "alpha": float(alpha),
        "m": int(m),
        "pi_ci95": pi_summary,
    }
    if nti_samples:
        nti_sorted = sorted(nti_samples)
        out["nti_ci95"] = {
            "mean": sum(nti_sorted) / len(nti_sorted),
            "ci95_lo": _percentile(nti_sorted, 0.025),
            "ci95_hi": _percentile(nti_sorted, 0.975),
        }
    return out
