#!/usr/bin/env python3
"""Exact alpha-Rank, Hodge Non-Transitivity, Tarjan Sink-SCC, Bootstrap CI,
and Asymmetric Metagame Autobalancing Library + CLI.

Implements:
- Omidshafiei et al. (Scientific Reports 2019): single-population and
  multi-population alpha-Rank with overflow-safe Fermi-Dirac fixation
  probabilities, exact alpha -> infinity better-response Tarjan Sink-SCC
  analysis, and alpha-sweep Kendall tau stability.
- Jiang et al. (2011) / Balduzzi et al. (2018): exact combinatorial Hodge
  decomposition and Non-Transitivity Index (NTI in [0, 1]).
- Hernandez et al. (IEEE CoG 2020): asymmetric target metagame graph evaluator
  with banded hinge MSE loss over Tier 1/2/3 envelopes + bilateral matchups +
  alpha-Rank anti-dominance/anti-trap regularizer, paired with pure-Python
  SimpleCMAES optimizer and parallel ew4-playthrough.exe matrix harvesters.

Zero external dependencies (pure Python 3.11 standard library).

CLI:
  python tools/metagame_alpha_rank.py --self-test
  python tools/metagame_alpha_rank.py analyze --input <payoff.json> [--output <report.json>]
  python tools/metagame_alpha_rank.py harvest-doctrine-matrix ...
  python tools/metagame_alpha_rank.py harvest-9power-metagame ...
"""

from __future__ import annotations

import argparse
import csv
import itertools
import json
import math
import random
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path
from typing import Any, Callable, Dict, Iterable, List, Optional, Sequence, Tuple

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


# ---------------------------------------------------------------------------
# 7. Hernandez et al. (IEEE CoG 2020) Asymmetric Target Metagame Graph Evaluator
# ---------------------------------------------------------------------------

DEFAULT_1805_TARGET_SPEC: Dict[str, Any] = {
    "tiers": {
        "tier1": {
            "nations": ["fra", "gbr"],
            "survival_band": [0.80, 1.00],
            "win_share_band": [0.14, 0.32],
            "city_retention_band": [0.85, 1.65],
        },
        "tier2": {
            "nations": ["aus", "rus", "pru", "spa", "tur", "chi"],
            "survival_band": [0.55, 0.98],
            "win_share_band": [0.04, 0.24],
            "city_retention_band": [0.65, 1.45],
        },
        "tier3": {
            "nations": ["hai"],
            "survival_band": [0.35, 0.95],
            "win_share_band": [0.00, 0.12],
            "city_retention_band": [0.50, 1.35],
        },
    },
    "bilateral_bands": {
        "fra_vs_gbr": [0.35, 0.65],
        "fra_vs_aus": [0.42, 0.72],
        "fra_vs_rus": [0.38, 0.68],
        "fra_vs_pru": [0.45, 0.75],
        "gbr_vs_spa": [0.45, 0.75],
        "rus_vs_tur": [0.42, 0.72],
    },
    "alpha_rank_bounds": {
        "max_pi_cap": 0.45,
        "min_pi_floor": 0.05,
    },
    "weights": {
        "tier_survival": 2.0,
        "tier_win_share": 3.0,
        "tier_city_retention": 1.0,
        "bilateral": 1.5,
        "alpha_rank": 2.0,
    },
}


def banded_hinge(val: float, band: Sequence[float]) -> float:
    lo, hi = float(band[0]), float(band[1])
    if val < lo:
        return lo - val
    if val > hi:
        return val - hi
    return 0.0


def evaluate_asymmetric_metagame(
    bilateral_edges: Dict[str, float],
    nation_metrics: Dict[str, Dict[str, float]],
    alpha_rank_pi: Sequence[float],
    target_spec: Optional[Dict[str, Any]] = None,
) -> Dict[str, Any]:
    """Compute Hernandez et al. (2020) banded hinge MSE loss L_meta(theta).

    Preserves historical 1805 Tier-1/2/3 asymmetry (never forces France == Haiti
    win rates) while penalizing Tier-3 collapse, Tier-1 runaway hegemony (>32%),
    bilateral matchup lopsidedness, and alpha-Rank strategy dominance/zero-traps.
    """
    spec = target_spec or DEFAULT_1805_TARGET_SPEC
    weights = spec.get("weights", DEFAULT_1805_TARGET_SPEC["weights"])
    violations: List[Dict[str, Any]] = []

    loss_surv = 0.0
    loss_win = 0.0
    loss_city = 0.0
    for tier_name, t_cfg in spec.get("tiers", {}).items():
        for nation in t_cfg.get("nations", []):
            if nation not in nation_metrics:
                continue
            nm = nation_metrics[nation]
            for metric_key, band_key, acc_name in (
                ("survival", "survival_band", "surv"),
                ("win_share", "win_share_band", "win"),
                ("city_retention", "city_retention_band", "city"),
            ):
                if metric_key not in nm or band_key not in t_cfg:
                    continue
                h = banded_hinge(float(nm[metric_key]), t_cfg[band_key])
                if h > 0.0:
                    violations.append({
                        "scope": f"{tier_name}:{nation}:{metric_key}",
                        "value": float(nm[metric_key]),
                        "band": list(t_cfg[band_key]),
                        "hinge": h,
                    })
                if acc_name == "surv":
                    loss_surv += h * h
                elif acc_name == "win":
                    loss_win += h * h
                else:
                    loss_city += h * h

    loss_bilat = 0.0
    for edge_key, band in spec.get("bilateral_bands", {}).items():
        if edge_key not in bilateral_edges:
            continue
        val = float(bilateral_edges[edge_key])
        h = banded_hinge(val, band)
        if h > 0.0:
            violations.append({
                "scope": f"bilateral:{edge_key}",
                "value": val,
                "band": list(band),
                "hinge": h,
            })
        loss_bilat += h * h

    ar_cfg = spec.get("alpha_rank_bounds", {"max_pi_cap": 0.45, "min_pi_floor": 0.05})
    max_cap = float(ar_cfg.get("max_pi_cap", 0.45))
    min_floor = float(ar_cfg.get("min_pi_floor", 0.05))
    loss_ar = 0.0
    if alpha_rank_pi:
        max_p = max(alpha_rank_pi)
        if max_p > max_cap:
            h = max_p - max_cap
            loss_ar += h * h
            violations.append({"scope": "alpha_rank:dominance_cap", "value": max_p, "band": [0.0, max_cap], "hinge": h})
        for idx, p in enumerate(alpha_rank_pi):
            if p < min_floor:
                h = min_floor - p
                loss_ar += h * h
                violations.append({"scope": f"alpha_rank:zero_trap[{idx}]", "value": p, "band": [min_floor, 1.0], "hinge": h})

    total_loss = (
        float(weights.get("tier_survival", 2.0)) * loss_surv
        + float(weights.get("tier_win_share", 3.0)) * loss_win
        + float(weights.get("tier_city_retention", 1.0)) * loss_city
        + float(weights.get("bilateral", 1.5)) * loss_bilat
        + float(weights.get("alpha_rank", 2.0)) * loss_ar
    )

    return {
        "total_loss": total_loss,
        "components": {
            "tier_survival": loss_surv,
            "tier_win_share": loss_win,
            "tier_city_retention": loss_city,
            "bilateral": loss_bilat,
            "alpha_rank": loss_ar,
        },
        "violation_count": len(violations),
        "violations": violations,
    }


# ---------------------------------------------------------------------------
# 8. Pure-Python Bounded SimpleCMAES Optimizer (Jacobi Symmetric Eigendecomp)
# ---------------------------------------------------------------------------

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


# ---------------------------------------------------------------------------
# 9. Parallel Headless ew4-playthrough.exe Matrix Harvesters
# ---------------------------------------------------------------------------

def _parse_rounds_final_metrics(run_dir: Path) -> Dict[str, Dict[str, float]]:
    rounds_path = run_dir / "rounds.tsv"
    if not rounds_path.is_file():
        return {}
    first_by_country: Dict[str, Dict[str, float]] = {}
    last_by_country: Dict[str, Dict[str, float]] = {}
    with rounds_path.open("r", encoding="utf-8", newline="") as fh:
        for row in csv.DictReader(fh, delimiter="\t"):
            c = row["country"]
            rec = {
                "round": float(row["round"]),
                "cities": float(row["cities"]),
                "tiles": float(row["tiles"]),
                "strength": float(row["strength"]),
                "kills": float(row["kills"]),
                "defeated": float(row["defeated"]),
            }
            if c not in first_by_country:
                first_by_country[c] = rec
            last_by_country[c] = rec

    metrics: Dict[str, Dict[str, float]] = {}
    for c, fin in last_by_country.items():
        init = first_by_country[c]
        survived = 0.0 if fin["defeated"] > 0.5 else 1.0
        city_ret = fin["cities"] / max(1.0, init["cities"])
        str_ret = fin["strength"] / max(1.0, init["strength"])
        score = (
            (fin["cities"] - init["cities"]) / max(1.0, init["cities"])
            + 0.35 * math.log1p(max(0.0, fin["kills"])) / 10.0
            + 0.25 * (str_ret - 1.0)
            + 0.50 * survived
        )
        metrics[c] = {
            "survival": survived,
            "city_retention": city_ret,
            "strength_retention": str_ret,
            "final_cities": fin["cities"],
            "score": score,
        }
    return metrics


def _run_observe_once(
    exe: Path,
    assets: Path,
    scenario: str,
    seat: int,
    seed: int,
    rounds: int,
    out_dir: Path,
    tuning: str = "standard",
    rules: str = "steady",
    victory: str = "objectives",
) -> Path:
    if not (out_dir / "rounds.tsv").is_file():
        cmd = [
            str(exe), "observe", str(assets), scenario, str(seat), str(seed),
            "enhanced", "enhanced", rules, victory, str(rounds), str(out_dir), tuning,
        ]
        proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
        if proc.returncode != 0:
            raise RuntimeError(f"ew4-playthrough observe failed ({proc.returncode}): {proc.stderr[-500:]}")
    return out_dir


def cmd_harvest_doctrine_matrix(args: argparse.Namespace) -> int:
    doctrines = [d.strip() for d in args.doctrines.split(",") if d.strip()]
    seeds = [int(s.strip()) for s in args.seeds.split(",") if s.strip()]
    out_root = Path(args.output_dir)
    out_root.mkdir(parents=True, exist_ok=True)

    n = len(doctrines)
    per_seed_mats = [[[0.0] * n for _ in range(n)] for _ in range(len(seeds))]
    jobs = []
    with ThreadPoolExecutor(max_workers=args.workers) as pool:
        for s_idx, seed in enumerate(seeds):
            for i, d_a in enumerate(doctrines):
                for j, d_b in enumerate(doctrines):
                    run_dir = out_root / f"seed_{seed}_d{i}_vs_d{j}"
                    tuning = f"seat-doctrine={args.seat_a}:{d_a};seat-doctrine={args.seat_b}:{d_b}" if args.use_tuning else "standard"
                    fut = pool.submit(
                        _run_observe_once,
                        Path(args.exe), Path(args.assets), args.scenario,
                        args.seat_a, seed, args.rounds, run_dir, tuning,
                    )
                    jobs.append((fut, s_idx, i, j))
        for fut, s_idx, i, j in jobs:
            run_dir = fut.result()
            m = _parse_rounds_final_metrics(run_dir)
            sa = m.get(args.country_a, {}).get("score", 0.0)
            sb = m.get(args.country_b, {}).get("score", 0.0)
            per_seed_mats[s_idx][i][j] = sa - sb

    mean_mat = _avg_nested(per_seed_mats)
    ar = alpha_rank_singlepop(mean_mat, alpha=args.alpha, m=args.m)
    scc = tarjan_sink_sccs(mean_mat, multipop=False, m=args.m)
    hodge = hodge_non_transitivity_index(mean_mat)
    boot = bootstrap_alpha_rank(per_seed_mats, alpha=args.alpha, m=args.m, n_boot=args.n_boot)

    payload = {
        "mode": "doctrine_matrix",
        "doctrines": doctrines,
        "seeds": seeds,
        "mean_payoff": mean_mat,
        "per_seed_payoffs": per_seed_mats,
        "alpha_rank": ar,
        "sink_sccs": scc,
        "hodge": hodge,
        "bootstrap": boot,
    }
    out_file = out_root / "doctrine_alpha_rank_report.json"
    out_file.write_text(json.dumps(payload, indent=2), encoding="utf-8")
    print(f"Saved doctrine matrix alpha-Rank report to {out_file}")
    return 0


def cmd_harvest_9power_metagame(args: argparse.Namespace) -> int:
    seeds = [int(s.strip()) for s in args.seeds.split(",") if s.strip()]
    nations = ["fra", "gbr", "aus", "rus", "pru", "spa", "tur", "chi", "hai"]
    out_root = Path(args.output_dir)
    out_root.mkdir(parents=True, exist_ok=True)

    runs: List[Dict[str, Dict[str, float]]] = []
    with ThreadPoolExecutor(max_workers=args.workers) as pool:
        futs = [
            pool.submit(
                _run_observe_once,
                Path(args.exe), Path(args.assets), args.scenario,
                args.seat, seed, args.rounds, out_root / f"seed_{seed}", args.tuning,
            )
            for seed in seeds
        ]
        for fut in as_completed(futs):
            runs.append(_parse_rounds_final_metrics(fut.result()))

    nation_metrics: Dict[str, Dict[str, float]] = {}
    win_counts = {n: 0.0 for n in nations}
    for r in runs:
        ranked = sorted((n for n in nations if n in r), key=lambda x: r[x]["score"], reverse=True)
        if ranked:
            win_counts[ranked[0]] += 1.0

    for n in nations:
        vals = [r[n] for r in runs if n in r]
        if not vals:
            continue
        nation_metrics[n] = {
            "survival": sum(v["survival"] for v in vals) / len(vals),
            "city_retention": sum(v["city_retention"] for v in vals) / len(vals),
            "win_share": win_counts[n] / max(1, len(runs)),
        }

    # Bilateral pairwise win rates from head-to-head score comparison across seeds
    bilateral: Dict[str, float] = {}
    for edge_key in DEFAULT_1805_TARGET_SPEC["bilateral_bands"]:
        a, b = edge_key.split("_vs_")
        pairs = [(r[a]["score"], r[b]["score"]) for r in runs if a in r and b in r]
        if pairs:
            wins_a = sum(1.0 if sa > sb else (0.5 if sa == sb else 0.0) for sa, sb in pairs)
            bilateral[edge_key] = wins_a / len(pairs)

    # 9-power pairwise win-rate matrix for single-pop alpha-Rank
    mat = [[0.0] * len(nations) for _ in range(len(nations))]
    for i, na in enumerate(nations):
        for j, nb in enumerate(nations):
            if i == j:
                continue
            pairs = [(r[na]["score"], r[nb]["score"]) for r in runs if na in r and nb in r]
            if pairs:
                mat[i][j] = sum(1.0 if sa > sb else (0.5 if sa == sb else 0.0) for sa, sb in pairs) / len(pairs)

    ar = alpha_rank_singlepop(mat, alpha=args.alpha, m=args.m)
    meta_eval = evaluate_asymmetric_metagame(bilateral, nation_metrics, ar["pi"])
    payload = {
        "mode": "9power_metagame",
        "nations": nations,
        "seeds": seeds,
        "nation_metrics": nation_metrics,
        "bilateral_edges": bilateral,
        "alpha_rank": ar,
        "hernandez_metagame": meta_eval,
    }
    out_file = out_root / "metagame_9power_report.json"
    out_file.write_text(json.dumps(payload, indent=2), encoding="utf-8")
    print(f"Saved 9-power metagame report to {out_file} (L_meta={meta_eval['total_loss']:.6f})")
    return 0


def cmd_analyze(args: argparse.Namespace) -> int:
    data = json.loads(Path(args.input).read_text(encoding="utf-8"))
    multipop = bool(data.get("multipop", False))
    payoffs = data["payoffs"]
    m = int(args.m)
    alpha = float(args.alpha)

    ar = alpha_rank_multipop(payoffs, alpha, m=m) if multipop else alpha_rank_singlepop(payoffs, alpha, m=m)
    sweep = alpha_sweep(payoffs, alphas=DEFAULT_ALPHAS, multipop=multipop, m=m)
    scc = tarjan_sink_sccs(payoffs, multipop=multipop, m=m)
    report: Dict[str, Any] = {
        "multipop": multipop,
        "alpha_rank": ar,
        "alpha_sweep": sweep,
        "sink_sccs": scc,
    }
    if not multipop:
        report["hodge"] = hodge_non_transitivity_index(payoffs)
    if "per_seed_payoffs" in data:
        report["bootstrap"] = bootstrap_alpha_rank(
            data["per_seed_payoffs"], alpha=alpha, m=m, n_boot=args.n_boot, multipop=multipop
        )
    if "nation_metrics" in data and "bilateral_edges" in data:
        report["hernandez_metagame"] = evaluate_asymmetric_metagame(
            data["bilateral_edges"], data["nation_metrics"], ar["pi"], data.get("target_spec")
        )

    out_text = json.dumps(report, indent=2)
    if args.output:
        Path(args.output).write_text(out_text, encoding="utf-8")
        print(f"Wrote analysis report to {args.output}")
    else:
        print(out_text)
    return 0


# ---------------------------------------------------------------------------
# 10. Comprehensive Analytical --self-test Suite
# ---------------------------------------------------------------------------

def run_self_test() -> int:
    print("=== Running tools/metagame_alpha_rank.py --self-test ===")

    # (a) Rock-Paper-Scissors: pi = [1/3, 1/3, 1/3], 1 sink SCC of size 3, NTI = 1.0
    rps = [
        [0.0, -1.0, 1.0],
        [1.0, 0.0, -1.0],
        [-1.0, 1.0, 0.0],
    ]
    ar_rps = alpha_rank_singlepop(rps, alpha=10.0, m=50)
    assert ar_rps["l1_residual"] < 1e-11, f"RPS L1 residual too large: {ar_rps['l1_residual']}"
    for p in ar_rps["pi"]:
        assert abs(p - 1.0 / 3.0) < 1e-10, f"RPS pi not uniform: {ar_rps['pi']}"
    assert abs(ar_rps["n_eff"] - 3.0) < 1e-9
    scc_rps = tarjan_sink_sccs(rps, multipop=False, m=50)
    assert len(scc_rps["sink_sccs"]) == 1 and scc_rps["sink_sccs"][0]["size"] == 3
    assert scc_rps["sink_sccs"][0]["classification"] == "evolutionary_cycle"
    hodge_rps = hodge_non_transitivity_index(rps)
    assert abs(hodge_rps["nti"] - 1.0) < 1e-12, f"RPS NTI != 1.0: {hodge_rps['nti']}"
    print("[PASS] (a) Rock-Paper-Scissors: pi=[1/3,1/3,1/3], 1 sink SCC size=3, NTI=1.0")

    # (b) Strictly dominant strategy: pi -> [1, 0, 0], 1 singleton sink SCC, NTI = 0.0
    dom = [
        [0.0, 1.0, 2.0],
        [-1.0, 0.0, 1.0],
        [-2.0, -1.0, 0.0],
    ]
    ar_dom = alpha_rank_singlepop(dom, alpha=25.0, m=50)
    assert ar_dom["l1_residual"] < 1e-11
    assert ar_dom["pi"][0] > 0.999999 and ar_dom["pi"][1] < 1e-6 and ar_dom["pi"][2] < 1e-6, (
        f"Dominant strategy pi unexpected: {ar_dom['pi']}"
    )
    scc_dom = tarjan_sink_sccs(dom, multipop=False, m=50)
    assert len(scc_dom["sink_sccs"]) == 1 and scc_dom["sink_sccs"][0]["nodes"] == [0]
    assert scc_dom["sink_sccs"][0]["classification"] == "singleton_pure_nash_dominance"
    hodge_dom = hodge_non_transitivity_index(dom)
    assert abs(hodge_dom["nti"]) < 1e-12, f"Dominant NTI != 0.0: {hodge_dom['nti']}"
    print("[PASS] (b) Strictly dominant: pi->[1,0,0], singleton sink SCC {0}, NTI=0.0")

    # (c) 2-population asymmetric Matching Pennies: 4-node cycle sink SCC, uniform marginals 0.5/0.5
    mp_row = [[1.0, -1.0], [-1.0, 1.0]]
    mp_col = [[-1.0, 1.0], [1.0, -1.0]]
    ar_mp = alpha_rank_multipop([mp_row, mp_col], alpha=10.0, m=50)
    assert ar_mp["l1_residual"] < 1e-11
    for p in ar_mp["pi"]:
        assert abs(p - 0.25) < 1e-10, f"Matching Pennies joint pi not 0.25: {ar_mp['pi']}"
    for marg in ar_mp["marginals"]:
        assert abs(marg[0] - 0.5) < 1e-10 and abs(marg[1] - 0.5) < 1e-10
    scc_mp = tarjan_sink_sccs([mp_row, mp_col], multipop=True, m=50)
    assert len(scc_mp["sink_sccs"]) == 1 and scc_mp["sink_sccs"][0]["size"] == 4
    assert scc_mp["sink_sccs"][0]["classification"] == "evolutionary_cycle"
    print("[PASS] (c) 2-pop Matching Pennies: 4-node cycle sink SCC, marginals=[0.5, 0.5]")

    # (d) Prisoner's Dilemma: unique Defect sink SCC {(1,1)}
    pd_p1 = [[3.0, 0.0], [5.0, 1.0]]
    pd_p2 = [[3.0, 5.0], [0.0, 1.0]]
    ar_pd = alpha_rank_multipop([pd_p1, pd_p2], alpha=15.0, m=50)
    assert ar_pd["l1_residual"] < 1e-11
    # Profile index 3 corresponds to (1, 1) = (Defect, Defect)
    assert ar_pd["pi"][3] > 0.999999, f"Prisoner's Dilemma Defect pi unexpected: {ar_pd['pi']}"
    scc_pd = tarjan_sink_sccs([pd_p1, pd_p2], multipop=True, m=50)
    assert len(scc_pd["sink_sccs"]) == 1 and scc_pd["sink_sccs"][0]["labels"] == [[1, 1]]
    assert scc_pd["sink_sccs"][0]["classification"] == "singleton_pure_nash_dominance"
    print("[PASS] (d) Prisoner's Dilemma: unique Defect sink SCC {(D, D)}")

    # (e) Extreme alpha = 1000 & 10000 zero-NaN numerical stability + alpha-sweep + bootstrap CI
    for extreme_a in (1000.0, 10000.0):
        for delta in (-100.0, -1.0, -1e-10, 0.0, 1e-10, 1.0, 100.0):
            val = fixation_prob_multipop(delta, extreme_a, m=50)
            assert math.isfinite(val) and 0.0 <= val <= 1.0
        r_rps_ext = alpha_rank_singlepop(rps, alpha=extreme_a, m=50)
        assert all(math.isfinite(x) for x in r_rps_ext["pi"]) and r_rps_ext["l1_residual"] < 1e-11
        assert all(abs(x - 1.0 / 3.0) < 1e-9 for x in r_rps_ext["pi"])
        r_dom_ext = alpha_rank_singlepop(dom, alpha=extreme_a, m=50)
        assert all(math.isfinite(x) for x in r_dom_ext["pi"]) and r_dom_ext["pi"][0] > 0.999999
        r_mp_ext = alpha_rank_multipop([mp_row, mp_col], alpha=extreme_a, m=50)
        assert all(math.isfinite(x) for x in r_mp_ext["pi"]) and r_mp_ext["l1_residual"] < 1e-11

    sw = alpha_sweep(dom, multipop=False, m=50)
    assert len(sw["curve"]) == len(DEFAULT_ALPHAS)
    # At moderate alpha all 3 ranks are strictly separated (tau=1.0); at large alpha dominated strategies tie at 0.0 (tau>=0.80)
    assert all(item["mean_tau"] > 0.80 for item in sw["adjacent_kendall_tau"]), sw["adjacent_kendall_tau"]
    assert abs(sw["adjacent_kendall_tau"][0]["mean_tau"] - 1.0) < 1e-9
    assert abs(sw["adjacent_kendall_tau"][-1]["mean_tau"] - 1.0) < 1e-9

    # Bootstrap CI sanity check on noisy RPS matrices
    rng = random.Random(1805)
    seed_rps = [
        [[rps[i][j] + (0.0 if i == j else rng.gauss(0.0, 0.05)) for j in range(3)] for i in range(3)]
        for _ in range(12)
    ]
    boot = bootstrap_alpha_rank(seed_rps, alpha=5.0, m=50, n_boot=120, seed=1805, multipop=False)
    assert boot["nti_ci95"]["ci95_lo"] > 0.85 and boot["nti_ci95"]["ci95_hi"] <= 1.0 + 1e-12
    print("[PASS] (e) Extreme alpha=1000/10000 zero-NaN stability + sweep + bootstrap CIs")

    # (f) Hernandez et al. (2020) Asymmetric Banded Loss + SimpleCMAES verification
    healthy_nations = {
        "fra": {"survival": 0.95, "win_share": 0.24, "city_retention": 1.25},
        "gbr": {"survival": 0.95, "win_share": 0.22, "city_retention": 1.15},
        "aus": {"survival": 0.80, "win_share": 0.12, "city_retention": 0.95},
        "rus": {"survival": 0.88, "win_share": 0.14, "city_retention": 1.05},
        "pru": {"survival": 0.72, "win_share": 0.08, "city_retention": 0.90},
        "spa": {"survival": 0.75, "win_share": 0.06, "city_retention": 0.88},
        "tur": {"survival": 0.78, "win_share": 0.06, "city_retention": 0.92},
        "chi": {"survival": 0.90, "win_share": 0.06, "city_retention": 1.02},
        "hai": {"survival": 0.65, "win_share": 0.02, "city_retention": 0.85},
    }
    healthy_edges = {
        "fra_vs_gbr": 0.52, "fra_vs_aus": 0.58, "fra_vs_rus": 0.54,
        "fra_vs_pru": 0.60, "gbr_vs_spa": 0.60, "rus_vs_tur": 0.58,
    }
    healthy_pi = [0.22, 0.20, 0.14, 0.14, 0.10, 0.08, 0.06, 0.06]
    eval_ok = evaluate_asymmetric_metagame(healthy_edges, healthy_nations, healthy_pi)
    assert eval_ok["total_loss"] == 0.0 and eval_ok["violation_count"] == 0, f"Expected 0 loss: {eval_ok}"

    # Tier 3 Haiti collapse -> strictly positive loss
    haiti_collapse = {k: dict(v) for k, v in healthy_nations.items()}
    haiti_collapse["hai"]["survival"] = 0.05
    eval_hai = evaluate_asymmetric_metagame(healthy_edges, haiti_collapse, healthy_pi)
    assert eval_hai["total_loss"] > 0.0 and eval_hai["components"]["tier_survival"] > 0.0

    # Tier 1 runaway hegemony > 32% -> strictly positive loss
    runaway_fra = {k: dict(v) for k, v in healthy_nations.items()}
    runaway_fra["fra"]["win_share"] = 0.55
    eval_fra = evaluate_asymmetric_metagame(healthy_edges, runaway_fra, healthy_pi)
    assert eval_fra["total_loss"] > 0.0 and eval_fra["components"]["tier_win_share"] > 0.0

    # SimpleCMAES optimization on a 3D convex bowl with bounds
    opt = SimpleCMAES(mean=[0.0, 0.0, 0.0], sigma=0.5, bounds=[(-2.0, 2.0)] * 3, seed=1805)
    best_x, best_f = opt.optimize(lambda v: (v[0] - 0.8) ** 2 + 2.0 * (v[1] + 0.5) ** 2 + 0.5 * (v[2] - 0.3) ** 2, generations=35)
    assert best_f < 1e-4, f"SimpleCMAES failed to converge: best_f={best_f}, best_x={best_x}"
    print(
        f"[PASS] (f) Hernandez asymmetric loss (healthy=0.0, haiti_collapse={eval_hai['total_loss']:.4f}, "
        f"runaway_fra={eval_fra['total_loss']:.4f}) & SimpleCMAES (best_f={best_f:.2e})"
    )
    print("[PASS] ALL metagame_alpha_rank.py self-tests PASSED!")
    return 0


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="alpha-Rank & Asymmetric Metagame Autobalancing Tool")
    parser.add_argument("--self-test", action="store_true", help="Run analytical verification suite")
    sub = parser.add_subparsers(dest="command")

    p_an = sub.add_parser("analyze", help="Analyze a payoff matrix/tensor JSON")
    p_an.add_argument("--input", required=True)
    p_an.add_argument("--output", default=None)
    p_an.add_argument("--alpha", type=float, default=10.0)
    p_an.add_argument("--m", type=int, default=50)
    p_an.add_argument("--n-boot", type=int, default=300)

    p_dm = sub.add_parser("harvest-doctrine-matrix", help="Harvest doctrine payoff matrix via ew4-playthrough.exe")
    p_dm.add_argument("--exe", required=True)
    p_dm.add_argument("--assets", required=True)
    p_dm.add_argument("--scenario", default="world1805.btl")
    p_dm.add_argument("--seat-a", type=int, default=0)
    p_dm.add_argument("--seat-b", type=int, default=1)
    p_dm.add_argument("--country-a", default="fra")
    p_dm.add_argument("--country-b", default="gbr")
    p_dm.add_argument("--doctrines", default="balanced,continental_push,defensive_depth,maritime_flank,coalition_support")
    p_dm.add_argument("--seeds", default="1805,1806,1807")
    p_dm.add_argument("--rounds", type=int, default=20)
    p_dm.add_argument("--workers", type=int, default=4)
    p_dm.add_argument("--alpha", type=float, default=10.0)
    p_dm.add_argument("--m", type=int, default=50)
    p_dm.add_argument("--n-boot", type=int, default=300)
    p_dm.add_argument("--use-tuning", action="store_true")
    p_dm.add_argument("--output-dir", required=True)

    p_9p = sub.add_parser("harvest-9power-metagame", help="Harvest 9-power asymmetric metagame via ew4-playthrough.exe")
    p_9p.add_argument("--exe", required=True)
    p_9p.add_argument("--assets", required=True)
    p_9p.add_argument("--scenario", default="world1805.btl")
    p_9p.add_argument("--seat", type=int, default=0)
    p_9p.add_argument("--seeds", default="1805,1806,1807,1808")
    p_9p.add_argument("--rounds", type=int, default=30)
    p_9p.add_argument("--tuning", default="standard")
    p_9p.add_argument("--workers", type=int, default=4)
    p_9p.add_argument("--alpha", type=float, default=10.0)
    p_9p.add_argument("--m", type=int, default=50)
    p_9p.add_argument("--output-dir", required=True)

    args = parser.parse_args(argv)
    if args.self_test:
        return run_self_test()
    if args.command == "analyze":
        return cmd_analyze(args)
    if args.command == "harvest-doctrine-matrix":
        return cmd_harvest_doctrine_matrix(args)
    if args.command == "harvest-9power-metagame":
        return cmd_harvest_9power_metagame(args)
    parser.print_help()
    return 1


if __name__ == "__main__":
    sys.exit(main())
