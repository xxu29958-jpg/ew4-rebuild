#!/usr/bin/env python3
"""Offline MAP-Elites Quality-Diversity Doctrine Illumination Solver.

Implements Perez-Liebana et al. (IEEE CoG 2021) + Vassiliades & Mouret
(GECCO 2018 Iso+LineDD & CVT-MAP-Elites) over headless ew4-playthrough.exe
runs to discover diverse, competitive 1805 operational doctrine archetypes:
  - continental_push
  - defensive_depth
  - maritime_flank
  - coalition_support

Zero external dependencies (pure Python 3.11 standard library).

CLI:
  python tools/map_elites_doctrines.py --self-test
  python tools/map_elites_doctrines.py --run --exe <path> --assets <dir> --output-dir <dir> ...
  python tools/map_elites_doctrines.py --validate --archive <archive.json> --exe <path> --assets <dir> ...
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
import tempfile
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path
from typing import Any, Callable, Dict, Iterable, List, Optional, Sequence, Tuple

WEIGHT_DIM = 8
WEIGHT_MIN = 25
WEIGHT_MAX = 200
BALANCED_WEIGHTS: Tuple[int, ...] = (100,) * WEIGHT_DIM
# Exact field order matching ew4::rules::DoctrineWeightProfile (src/rules/combat_inputs.hpp)
WEIGHT_NAMES: Tuple[str, ...] = (
    "offense_tempo",
    "depth_defense",
    "siege_concentration",
    "amphibious_projection",
    "coalition_aid_priority",
    "economic_development",
    "reserve_retention",
    "flank_maneuver",
)

# Normalized mapping covering both human string action names and C++ AiCommandKind integers
COMMAND_KIND_MAP: Dict[str, str] = {
    "1": "move",
    "move": "move",
    "3": "attack",
    "attack": "attack",
    "10": "attack",  # steady_attack
    "steady_attack": "attack",
    "4": "card",
    "card": "card",
    "9": "commander",
    "commander": "commander",
    "11": "manufacture",
    "manufacture": "manufacture",
    "12": "dispatch",
    "dispatch": "dispatch",
    "13": "trade",
    "trade": "trade",
    "15": "reform",
    "reform": "reform",
    "17": "repair",
    "repair": "repair",
    "end": "end",
}

DEFAULT_R7_SAMPLE_DIR = Path(
    r"D:\Codex-EW4\20261110\v33-algo-excellence\r7-research\historical-dice-survival\seed_1805"
)

QUADRANT_ARCHETYPES: Tuple[Tuple[str, Tuple[float, float], Tuple[Tuple[float, float], Tuple[float, float]]], ...] = (
    ("continental_push", (0.80, 0.20), ((0.50, 1.00), (0.00, 0.50))),
    ("defensive_depth", (0.20, 0.20), ((0.00, 0.50), (0.00, 0.50))),
    ("maritime_flank", (0.80, 0.80), ((0.50, 1.00), (0.50, 1.00))),
    ("coalition_support", (0.25, 0.80), ((0.00, 0.50), (0.50, 1.00))),
)


def _clamp01(x: float) -> float:
    return max(0.0, min(1.0, float(x)))


def _safe_float(row: Dict[str, str], key: str, default: float = 0.0) -> float:
    raw = row.get(key)
    if raw is None or raw == "":
        return default
    try:
        v = float(raw)
        return v if math.isfinite(v) else default
    except ValueError:
        return default


# ---------------------------------------------------------------------------
# 1. Real-Log Phenotypic Behavioral Descriptor & Performance Extractor
# ---------------------------------------------------------------------------

def extract_run_metrics(outdir: Path, seat: int) -> Dict[str, Any]:
    """Extract phenotypic BDs (BD1, BD2, BD3 in [0, 1]) and raw score J from real EW4 logs.

    Gracefully supports both current R7 TSV schemas and future Wave 1/4 enriched columns
    in rounds.tsv, commands.tsv, cities.tsv, theater-metrics.tsv, and isolated-forces.tsv.
    """
    outdir = Path(outdir)
    rounds_path = outdir / "rounds.tsv"
    if not rounds_path.is_file():
        raise FileNotFoundError(f"Missing rounds.tsv in {outdir}")

    seat_rounds: List[Dict[str, str]] = []
    max_global_round = 1
    with rounds_path.open("r", encoding="utf-8", newline="") as fh:
        for row in csv.DictReader(fh, delimiter="\t"):
            r_num = int(_safe_float(row, "round", 1))
            if r_num > max_global_round:
                max_global_round = r_num
            if int(_safe_float(row, "seat", -1)) == seat:
                seat_rounds.append(row)

    if not seat_rounds:
        raise ValueError(f"Seat {seat} not found in {rounds_path}")

    r0 = seat_rounds[0]
    rf = seat_rounds[-1]
    country_tag = r0.get("country", f"seat_{seat}")
    n_rounds = len(seat_rounds)

    # Commands breakdown
    cmd_counts: Dict[str, int] = {
        "move": 0, "attack": 0, "card": 0, "trade": 0, "reform": 0,
        "repair": 0, "manufacture": 0, "dispatch": 0, "commander": 0, "end": 0,
    }
    commands_path = outdir / "commands.tsv"
    if commands_path.is_file():
        with commands_path.open("r", encoding="utf-8", newline="") as fh:
            for row in csv.DictReader(fh, delimiter="\t"):
                if int(_safe_float(row, "seat", -1)) != seat:
                    continue
                norm = COMMAND_KIND_MAP.get((row.get("kind") or "").strip(), "other")
                if norm in cmd_counts:
                    cmd_counts[norm] += 1

    # City flip counts from cities.tsv
    cities_gained_log = 0
    cities_lost_log = 0
    cities_path = outdir / "cities.tsv"
    if cities_path.is_file():
        with cities_path.open("r", encoding="utf-8", newline="") as fh:
            for row in csv.DictReader(fh, delimiter="\t"):
                if int(_safe_float(row, "new_seat", -1)) == seat:
                    cities_gained_log += 1
                if int(_safe_float(row, "previous_seat", -1)) == seat:
                    cities_lost_log += 1

    # Theater metrics
    tm_rows: List[Dict[str, str]] = []
    tm_path = outdir / "theater-metrics.tsv"
    if tm_path.is_file():
        with tm_path.open("r", encoding="utf-8", newline="") as fh:
            for row in csv.DictReader(fh, delimiter="\t"):
                if int(_safe_float(row, "seat", -1)) == seat:
                    tm_rows.append(row)

    # Isolated forces fallback
    iso_rows_count = 0
    iso_path = outdir / "isolated-forces.tsv"
    if iso_path.is_file():
        with iso_path.open("r", encoding="utf-8", newline="") as fh:
            for row in csv.DictReader(fh, delimiter="\t"):
                if int(_safe_float(row, "seat", -1)) == seat:
                    iso_rows_count += 1

    # Aggregate statistics from rounds.tsv
    init_cities = max(1.0, _safe_float(r0, "cities", 1.0))
    fin_cities = _safe_float(rf, "cities", 0.0)
    init_str = max(1.0, _safe_float(r0, "strength", 1.0))
    fin_str = _safe_float(rf, "strength", 0.0)
    final_kills = _safe_float(rf, "kills", 0.0)
    defeated = _safe_float(rf, "defeated", 0.0) > 0.5

    total_city_gains = max(sum(_safe_float(r, "city_gains") for r in seat_rounds), float(cities_gained_log))
    total_units_removed = sum(_safe_float(r, "units_removed") for r in seat_rounds)
    total_units_created = sum(_safe_float(r, "units_created") for r in seat_rounds)
    mean_units = sum(_safe_float(r, "units") for r in seat_rounds) / max(1, n_rounds)
    mean_ships = sum(_safe_float(r, "ships") for r in seat_rounds) / max(1, n_rounds)
    advance_rounds = sum(1 for r in seat_rounds if int(_safe_float(r, "mission", 1)) == 0)
    expedition_rounds = sum(
        1 for r in seat_rounds
        if _safe_float(r, "expedition_transport") > 0 or _safe_float(r, "expedition_ship") > 0
    )
    depot_active_rounds = sum(
        1 for r in seat_rounds
        if _safe_float(r, "manufacturing") > 0 or _safe_float(r, "depot_stock") > 0
    )
    alive_rounds = sum(1 for r in seat_rounds if _safe_float(r, "defeated") < 0.5)

    # Aggregate statistics from theater-metrics.tsv (with Wave 1/4 enriched optional column support)
    if tm_rows:
        mean_dirs = sum(_safe_float(r, "directive_count") for r in tm_rows) / len(tm_rows)
        mean_reserves = sum(_safe_float(r, "assigned_reserves") for r in tm_rows) / len(tm_rows)
        mean_support_money = sum(_safe_float(r, "support_money") for r in tm_rows) / len(tm_rows)
        mean_support_ind = sum(_safe_float(r, "support_industry") for r in tm_rows) / len(tm_rows)
        mean_isolated = sum(_safe_float(r, "isolated_units") for r in tm_rows) / len(tm_rows)
        max_heg_ctrl = max(_safe_float(r, "hegemony_controlled") for r in tm_rows)
        max_heg_tot = max(_safe_float(r, "hegemony_total") for r in tm_rows)
        max_dip_events = max(_safe_float(r, "diplomatic_events") for r in tm_rows)
        has_adv_dir = "advance_directives" in tm_rows[0]
        if has_adv_dir:
            tot_d = sum(max(0.0, _safe_float(r, "directive_count")) for r in tm_rows)
            adv_d = sum(max(0.0, _safe_float(r, "advance_directives")) for r in tm_rows)
            adv_directive_frac = (adv_d / tot_d) if tot_d > 0 else (advance_rounds / max(1, n_rounds))
        else:
            adv_directive_frac = advance_rounds / max(1, n_rounds)
        has_aid_sent = "aid_sent" in tm_rows[0]
        aid_sent_avg = (
            sum(_safe_float(r, "aid_sent") for r in tm_rows) / len(tm_rows)
            if has_aid_sent else 0.0
        )
        has_econ_ratio = "econ_spend_ratio" in tm_rows[0]
        enriched_econ_ratio = (
            sum(_safe_float(r, "econ_spend_ratio") for r in tm_rows) / len(tm_rows)
            if has_econ_ratio else None
        )
    else:
        mean_dirs = 1.0
        mean_reserves = 0.0
        mean_support_money = 0.0
        mean_support_ind = 0.0
        mean_isolated = iso_rows_count / max(1, n_rounds)
        max_heg_ctrl = 0.0
        max_heg_tot = 0.0
        max_dip_events = 0.0
        adv_directive_frac = advance_rounds / max(1, n_rounds)
        aid_sent_avg = 0.0
        enriched_econ_ratio = None

    # --- BD1: Operational Aggression & Tempo in [0, 1] ---
    combat_moves = cmd_counts["attack"] + cmd_counts["move"] + cmd_counts["repair"]
    attack_frac = cmd_counts["attack"] / max(1, combat_moves)
    attack_tempo = _clamp01(attack_frac / 0.35)
    capture_tempo = _clamp01((total_city_gains / max(1.0, n_rounds)) / 0.60)
    bd1 = _clamp01(0.45 * _clamp01(adv_directive_frac) + 0.35 * attack_tempo + 0.20 * capture_tempo)

    # --- BD2: Maritime/Coalition Projection vs Continental Concentration in [0, 1] ---
    naval_share = _clamp01((mean_ships / max(1.0, mean_units)) / 0.32)
    theater_spread = _clamp01(max(0.0, mean_dirs - 1.0) / 6.5)
    coalition_signal = _clamp01(
        0.50 * (expedition_rounds / max(1, n_rounds))
        + 0.30 * _clamp01((max_dip_events + aid_sent_avg / 50.0) / 6.0)
        + 0.20 * _clamp01(mean_reserves / 4.0)
    )
    bd2 = _clamp01(0.48 * naval_share + 0.32 * theater_spread + 0.20 * coalition_signal)

    # --- BD3: Economic-to-Military Investment Ratio in [0, 1] ---
    econ_cmds = (
        cmd_counts["trade"] + cmd_counts["reform"] + cmd_counts["repair"]
        + cmd_counts["manufacture"] + cmd_counts["dispatch"]
    )
    total_active_cmds = sum(v for k, v in cmd_counts.items() if k != "end")
    econ_cmd_share = _clamp01((econ_cmds / max(1, total_active_cmds)) / 0.14)
    support_invest = _clamp01((mean_support_money + mean_support_ind) / 85.0)
    depot_invest = _clamp01(depot_active_rounds / max(1, n_rounds))
    if enriched_econ_ratio is not None:
        bd3 = _clamp01(0.50 * _clamp01(enriched_econ_ratio) + 0.30 * econ_cmd_share + 0.20 * support_invest)
    else:
        bd3 = _clamp01(0.50 * econ_cmd_share + 0.35 * support_invest + 0.15 * depot_invest)

    # --- Raw Faction Performance Score J_{s, sigma}(w) ---
    norm_city_delta = max(-1.0, min(2.0, (fin_cities - init_cities) / init_cities))
    log_kd = max(-2.5, min(2.5, math.log((final_kills + 1.0) / (total_units_removed + 1.0))))
    norm_str_delta = max(-1.0, min(2.5, (fin_str - init_str) / init_str))
    if max_heg_tot > 0.0:
        heg_progress = max_heg_ctrl / max_heg_tot
    else:
        heg_progress = _clamp01(fin_cities / max(1.0, init_cities * 1.5))
    survival_term = 1.0 if not defeated else -1.5 * (1.0 - alive_rounds / max(1.0, max_global_round))
    isolation_penalty = 0.35 * min(2.0, mean_isolated / max(1.0, mean_units))

    raw_score = (
        2.00 * norm_city_delta
        + 0.45 * log_kd
        + 0.65 * norm_str_delta
        + 0.85 * heg_progress
        + 0.75 * survival_term
        - isolation_penalty
    )

    return {
        "seat": seat,
        "country": country_tag,
        "rounds": n_rounds,
        "bd": [bd1, bd2, bd3],
        "bd1_aggression": bd1,
        "bd2_maritime_coalition": bd2,
        "bd3_economy_ratio": bd3,
        "score": raw_score,
        "components": {
            "norm_city_delta": norm_city_delta,
            "log_kd": log_kd,
            "norm_str_delta": norm_str_delta,
            "hegemony_progress": heg_progress,
            "survival_term": survival_term,
            "isolation_penalty": isolation_penalty,
            "init_cities": init_cities,
            "final_cities": fin_cities,
            "final_kills": final_kills,
            "units_created": total_units_created,
            "units_removed": total_units_removed,
            "defeated": defeated,
            "commands": cmd_counts,
        },
    }


# ---------------------------------------------------------------------------
# 2. Baseline-Normalized CVaR Fitness & CVT / 2D Grid Archive
# ---------------------------------------------------------------------------

def compute_cvar_fitness(
    candidate_scores: Sequence[float],
    baseline_scores: Sequence[float],
    tail_alpha: float = 0.25,
    cvar_weight: float = 0.35,
) -> Dict[str, float]:
    """Compute F(w) = mean(Delta J) - 0.35 * CVaR_{0.25}^loss on Common Random Numbers seeds."""
    if not candidate_scores or len(candidate_scores) != len(baseline_scores):
        raise ValueError("Candidate and baseline score lists must have identical non-zero length")
    deltas = [c - b for c, b in zip(candidate_scores, baseline_scores)]
    n = len(deltas)
    mean_delta = sum(deltas) / n

    # Downside losses relative to neutral balanced baseline (sorted descending)
    losses = sorted((max(0.0, -d) for d in deltas), reverse=True)
    q = tail_alpha * n
    if q <= 1.0:
        cvar_loss = losses[0]
    else:
        k = int(math.floor(q))
        rem = q - k
        total = sum(losses[:k])
        if rem > 1e-12 and k < n:
            total += rem * losses[k]
        cvar_loss = total / q

    fitness = mean_delta - cvar_weight * cvar_loss
    return {
        "fitness": fitness,
        "mean_delta": mean_delta,
        "cvar_loss": cvar_loss,
        "min_delta": min(deltas),
        "max_delta": max(deltas),
    }


def build_cvt_centroids_3d(k: int = 64, seed: int = 1805, n_samples: int = 4096, lloyd_iters: int = 18) -> List[List[float]]:
    """Deterministic Centroidal Voronoi Tessellation centroids in [0, 1]^3 via Lloyd's k-means."""
    rng = random.Random(seed)
    # Quasi-stratified initial centroids (4x4x4 lattice when k==64, else uniform)
    centroids: List[List[float]] = []
    side = int(round(k ** (1.0 / 3.0)))
    if side * side * side == k:
        for ix in range(side):
            for iy in range(side):
                for iz in range(side):
                    centroids.append([
                        (ix + 0.5) / side + rng.uniform(-0.02, 0.02),
                        (iy + 0.5) / side + rng.uniform(-0.02, 0.02),
                        (iz + 0.5) / side + rng.uniform(-0.02, 0.02),
                    ])
    else:
        for _ in range(k):
            centroids.append([rng.random(), rng.random(), rng.random()])

    samples = [[rng.random(), rng.random(), rng.random()] for _ in range(n_samples)]
    for _ in range(lloyd_iters):
        sums = [[0.0, 0.0, 0.0] for _ in range(k)]
        counts = [0] * k
        for pt in samples:
            best_c = 0
            best_d2 = float("inf")
            px, py, pz = pt
            for ci, c in enumerate(centroids):
                dx = px - c[0]
                dy = py - c[1]
                dz = pz - c[2]
                d2 = dx * dx + dy * dy + dz * dz
                if d2 < best_d2:
                    best_d2 = d2
                    best_c = ci
            sums[best_c][0] += px
            sums[best_c][1] += py
            sums[best_c][2] += pz
            counts[best_c] += 1
        for ci in range(k):
            if counts[ci] > 0:
                inv = 1.0 / counts[ci]
                centroids[ci] = [sums[ci][0] * inv, sums[ci][1] * inv, sums[ci][2] * inv]
    return centroids


class MapElitesArchive:
    """Supports both 2D 8x8 Grid MAP-Elites and 3D K=64 CVT-MAP-Elites with checkpointing."""

    def __init__(
        self,
        mode: str = "grid2d",
        grid_bins: int = 8,
        cvt_k: int = 64,
        qd_offset: float = -2.0,
        cvt_centroids: Optional[List[List[float]]] = None,
    ) -> None:
        if mode not in ("grid2d", "cvt3d"):
            raise ValueError(f"Unsupported archive mode: {mode}")
        self.mode = mode
        self.grid_bins = grid_bins
        self.cvt_k = cvt_k
        self.qd_offset = float(qd_offset)
        self.centroids: List[List[float]] = (
            cvt_centroids if cvt_centroids is not None
            else (build_cvt_centroids_3d(cvt_k) if mode == "cvt3d" else [])
        )
        self.cells: Dict[str, Dict[str, Any]] = {}
        self.history: List[Dict[str, Any]] = []
        self.total_evaluations = 0

    @property
    def capacity(self) -> int:
        return (self.grid_bins * self.grid_bins) if self.mode == "grid2d" else self.cvt_k

    def cell_key(self, bd: Sequence[float]) -> str:
        if self.mode == "grid2d":
            bx = min(self.grid_bins - 1, max(0, int(_clamp01(bd[0]) * self.grid_bins)))
            by = min(self.grid_bins - 1, max(0, int(_clamp01(bd[1]) * self.grid_bins)))
            return f"{bx},{by}"
        x, y, z = _clamp01(bd[0]), _clamp01(bd[1]), _clamp01(bd[2])
        best_i = 0
        best_d2 = float("inf")
        for i, c in enumerate(self.centroids):
            d2 = (x - c[0]) ** 2 + (y - c[1]) ** 2 + (z - c[2]) ** 2
            if d2 < best_d2:
                best_d2 = d2
                best_i = i
        return f"cvt_{best_i}"

    def add(self, genome: Sequence[float], bd: Sequence[float], fitness: float, meta: Optional[Dict[str, Any]] = None) -> bool:
        self.total_evaluations += 1
        key = self.cell_key(bd)
        prev = self.cells.get(key)
        if prev is None or fitness > prev["fitness"]:
            self.cells[key] = {
                "cell": key,
                "genome": [int(round(v)) for v in genome],
                "bd": [float(bd[0]), float(bd[1]), float(bd[2]) if len(bd) > 2 else 0.5],
                "fitness": float(fitness),
                "meta": meta or {},
            }
            return True
        return False

    def metrics(self) -> Dict[str, Any]:
        n = len(self.cells)
        cov = n / max(1, self.capacity)
        if n == 0:
            return {"filled": 0, "capacity": self.capacity, "coverage": 0.0, "qd_score": 0.0, "median_fitness": 0.0, "max_fitness": 0.0}
        fits = sorted(e["fitness"] for e in self.cells.values())
        qd_score = sum(max(0.0, f - self.qd_offset) for f in fits)
        mid = n // 2
        med = fits[mid] if (n % 2 == 1) else 0.5 * (fits[mid - 1] + fits[mid])
        return {
            "filled": n,
            "capacity": self.capacity,
            "coverage": cov,
            "qd_score": qd_score,
            "median_fitness": med,
            "max_fitness": fits[-1],
            "total_evaluations": self.total_evaluations,
        }

    def record_generation(self, gen: int, added: int) -> Dict[str, Any]:
        snap = self.metrics()
        snap["generation"] = gen
        snap["added_or_improved"] = added
        self.history.append(snap)
        return snap

    def to_dict(self) -> Dict[str, Any]:
        return {
            "schema_version": 1,
            "mode": self.mode,
            "grid_bins": self.grid_bins,
            "cvt_k": self.cvt_k,
            "qd_offset": self.qd_offset,
            "centroids": self.centroids,
            "total_evaluations": self.total_evaluations,
            "cells": self.cells,
            "history": self.history,
            "summary": self.metrics(),
        }

    def save(self, path: Path) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(self.to_dict(), indent=2), encoding="utf-8")

    @classmethod
    def load(cls, path: Path) -> "MapElitesArchive":
        data = json.loads(path.read_text(encoding="utf-8"))
        arch = cls(
            mode=data["mode"],
            grid_bins=int(data["grid_bins"]),
            cvt_k=int(data["cvt_k"]),
            qd_offset=float(data["qd_offset"]),
            cvt_centroids=data.get("centroids") or None,
        )
        arch.cells = data.get("cells", {})
        arch.history = data.get("history", [])
        arch.total_evaluations = int(data.get("total_evaluations", 0))
        return arch


# ---------------------------------------------------------------------------
# 3. Iso+LineDD Variation Operator & Latin Hypercube Seeding
# ---------------------------------------------------------------------------

def clip_genome(vec: Sequence[float], lo: int = WEIGHT_MIN, hi: int = WEIGHT_MAX) -> List[int]:
    return [max(lo, min(hi, int(round(v)))) for v in vec]


def latin_hypercube_genomes(n: int, rng: random.Random, lo: int = WEIGHT_MIN, hi: int = WEIGHT_MAX) -> List[List[int]]:
    """Stratified Latin Hypercube Sampling over [lo, hi]^8."""
    if n <= 0:
        return []
    cols: List[List[float]] = []
    span = hi - lo
    for _ in range(WEIGHT_DIM):
        perm = list(range(n))
        rng.shuffle(perm)
        col = [lo + ((p + rng.random()) / n) * span for p in perm]
        cols.append(col)
    return [clip_genome([cols[d][i] for d in range(WEIGHT_DIM)], lo, hi) for i in range(n)]


def iso_linedd_mutate(
    archive: MapElitesArchive,
    rng: random.Random,
    sigma_iso: float = 12.0,
    sigma_line: float = 0.25,
    lo: int = WEIGHT_MIN,
    hi: int = WEIGHT_MAX,
) -> List[int]:
    """Vassiliades & Mouret (GECCO 2018) Iso+LineDD variation operator."""
    elites = list(archive.cells.values())
    if not elites:
        return [rng.randint(lo, hi) for _ in range(WEIGHT_DIM)]
    p1 = rng.choice(elites)["genome"]
    p2 = rng.choice(elites)["genome"]
    line_coeff = rng.gauss(0.0, sigma_line)
    child = [
        p1[d] + rng.gauss(0.0, sigma_iso) + line_coeff * (p2[d] - p1[d])
        for d in range(WEIGHT_DIM)
    ]
    return clip_genome(child, lo, hi)


def run_map_elites(
    evaluator: Callable[[List[int], int], Tuple[List[float], float, Dict[str, Any]]],
    archive: MapElitesArchive,
    n_init: int = 24,
    n_generations: int = 25,
    batch_size: int = 16,
    sigma_iso: float = 14.0,
    sigma_line: float = 0.28,
    seed: int = 1805,
    checkpoint_path: Optional[Path] = None,
    max_workers: int = 1,
) -> MapElitesArchive:
    """Execute MAP-Elites illumination with Iso+LineDD and optional checkpoint resume."""
    rng = random.Random(seed + len(archive.history) * 997)
    eval_counter = archive.total_evaluations

    def _eval_batch(genomes: List[List[int]]) -> List[Tuple[List[int], List[float], float, Dict[str, Any]]]:
        nonlocal eval_counter
        indexed = []
        for g in genomes:
            eval_counter += 1
            indexed.append((g, eval_counter))
        results: List[Tuple[List[int], List[float], float, Dict[str, Any]]] = []
        if max_workers <= 1:
            for g, eid in indexed:
                bd, fit, meta = evaluator(g, eid)
                results.append((g, bd, fit, meta))
        else:
            with ThreadPoolExecutor(max_workers=max_workers) as pool:
                fut_map = {pool.submit(evaluator, g, eid): g for g, eid in indexed}
                for fut in as_completed(fut_map):
                    g = fut_map[fut]
                    bd, fit, meta = fut.result()
                    results.append((g, bd, fit, meta))
        return results

    # Initial LHS + strategic corner seeding aligned with DoctrineWeightProfile order:
    # (offense_tempo, depth_defense, siege_concentration, amphibious_projection,
    #  coalition_aid_priority, economic_development, reserve_retention, flank_maneuver)
    if not archive.cells:
        strategic_seeds = [
            list(BALANCED_WEIGHTS),
            [175, 70, 165, 65, 75, 90, 80, 150],   # continental_push prior
            [65, 175, 80, 70, 95, 130, 155, 85],   # defensive_depth prior
            [155, 75, 115, 185, 130, 95, 90, 150], # maritime_flank prior
            [75, 130, 85, 145, 185, 145, 135, 95], # coalition_support prior
        ]
        n_lhs = max(0, n_init - len(strategic_seeds))
        init_genomes = strategic_seeds[:n_init] + latin_hypercube_genomes(n_lhs, rng)
        added = 0
        for g, bd, fit, meta in _eval_batch(init_genomes):
            if archive.add(g, bd, fit, meta):
                added += 1
        archive.record_generation(0, added)
        if checkpoint_path is not None:
            archive.save(checkpoint_path)

    start_gen = len(archive.history)
    for gen in range(start_gen, start_gen + n_generations):
        children = [
            iso_linedd_mutate(archive, rng, sigma_iso=sigma_iso, sigma_line=sigma_line)
            for _ in range(batch_size)
        ]
        added = 0
        for g, bd, fit, meta in _eval_batch(children):
            if archive.add(g, bd, fit, meta):
                added += 1
        archive.record_generation(gen, added)
        if checkpoint_path is not None:
            archive.save(checkpoint_path)

    return archive


# ---------------------------------------------------------------------------
# 4. Quadrant Archetype Extractor (Pairwise BD Separation >= 0.20)
# ---------------------------------------------------------------------------

def _bd_dist_2d(a: Sequence[float], b: Sequence[float]) -> float:
    return math.hypot(a[0] - b[0], a[1] - b[1])


def extract_quadrant_archetypes(
    archive: MapElitesArchive,
    min_bd_dist: float = 0.20,
    top_k_per_quad: int = 8,
) -> Dict[str, Any]:
    """Select 4 competitive distinct elites for continental_push, defensive_depth,
    maritime_flank, and coalition_support with all pairwise BD distances >= min_bd_dist.
    """
    elites = list(archive.cells.values())
    if not elites:
        raise ValueError("Cannot extract archetypes from an empty archive")

    cand_lists: List[List[Dict[str, Any]]] = []
    for name, ideal, ((xlo, xhi), (ylo, yhi)) in QUADRANT_ARCHETYPES:
        in_quad = [
            e for e in elites
            if (xlo - 1e-9) <= e["bd"][0] <= (xhi + 1e-9)
            and (ylo - 1e-9) <= e["bd"][1] <= (yhi + 1e-9)
        ]
        pool = in_quad if in_quad else elites
        # Rank candidates combining fitness and proximity to quadrant archetype center
        scored = sorted(
            pool,
            key=lambda e: e["fitness"] - 0.35 * _bd_dist_2d(e["bd"], ideal),
            reverse=True,
        )
        cand_lists.append(scored[:top_k_per_quad])

    best_combo: Optional[Tuple[Dict[str, Any], ...]] = None
    best_obj = -float("inf")

    for combo in itertools.product(*cand_lists):
        # Enforce distinct genomes/cells and strict pairwise BD distance >= min_bd_dist
        ok = True
        min_pair = float("inf")
        for i in range(4):
            for j in range(i + 1, 4):
                if combo[i]["cell"] == combo[j]["cell"]:
                    ok = False
                    break
                d = _bd_dist_2d(combo[i]["bd"], combo[j]["bd"])
                if d < min_pair:
                    min_pair = d
                if d < min_bd_dist:
                    ok = False
                    break
            if not ok:
                break
        if not ok:
            continue
        obj = sum(
            combo[i]["fitness"] - 0.20 * _bd_dist_2d(combo[i]["bd"], QUADRANT_ARCHETYPES[i][1])
            for i in range(4)
        )
        if obj > best_obj:
            best_obj = obj
            best_combo = combo

    if best_combo is None:
        # Relax gracefully by picking maximum-separation greedy fallback if archive is sparse
        chosen: List[Dict[str, Any]] = []
        for idx, (name, ideal, _) in enumerate(QUADRANT_ARCHETYPES):
            pool = cand_lists[idx]
            pick = max(
                pool,
                key=lambda e: (
                    min((_bd_dist_2d(e["bd"], c["bd"]) for c in chosen), default=1.0),
                    e["fitness"],
                ),
            )
            chosen.append(pick)
        best_combo = tuple(chosen)

    pairwise: Dict[str, float] = {}
    min_observed = float("inf")
    names = [q[0] for q in QUADRANT_ARCHETYPES]
    for i in range(4):
        for j in range(i + 1, 4):
            d = _bd_dist_2d(best_combo[i]["bd"], best_combo[j]["bd"])
            pairwise[f"{names[i]}__{names[j]}"] = d
            if d < min_observed:
                min_observed = d

    archetypes = {
        names[i]: {
            "cell": best_combo[i]["cell"],
            "genome": list(best_combo[i]["genome"]),
            "bd": list(best_combo[i]["bd"]),
            "fitness": float(best_combo[i]["fitness"]),
        }
        for i in range(4)
    }
    return {
        "archetypes": archetypes,
        "pairwise_bd_distances": pairwise,
        "min_pairwise_bd_distance": min_observed,
        "meets_separation_gate": min_observed >= min_bd_dist,
    }


# ---------------------------------------------------------------------------
# 5. C++20 Doctrine Preset Emitter
# ---------------------------------------------------------------------------

def emit_cpp_presets(out_path: Path, extracted: Dict[str, Any], provenance: Dict[str, Any]) -> None:
    """Emit warning-free C++20 ew4::rules::DoctrineWeightProfile preset table."""
    archetypes = extracted["archetypes"]
    rows = [("balanced", list(BALANCED_WEIGHTS), [0.5, 0.5, 0.5], 0.0)]
    for name, _, _ in QUADRANT_ARCHETYPES:
        a = archetypes[name]
        rows.append((name, a["genome"], a["bd"], a["fitness"]))

    lines = [
        "// AUTO-GENERATED by tools/map_elites_doctrines.py (Perez-Liebana et al. IEEE CoG 2021).",
        f"// Archive mode={provenance.get('mode', 'grid2d')} coverage={provenance.get('coverage', 0.0):.3f} "
        f"qd_score={provenance.get('qd_score', 0.0):.3f} "
        f"min_bd_sep={extracted.get('min_pairwise_bd_distance', 0.0):.3f}",
        f"// DoctrineWeightProfile order: {', '.join(WEIGHT_NAMES)}",
        "{",
    ]
    for name, genome, bd, fit in rows:
        vals = ", ".join(str(int(v)) for v in genome)
        lines.append(
            f"    // {name}: BD=({bd[0]:.3f}, {bd[1]:.3f}, {bd[2]:.3f}) CVaR_fit={fit:+.4f}"
        )
        lines.append(f'    {{"{name}", DoctrineWeightProfile{{{vals}}}}},')
    lines.append("}")
    lines.append("")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(lines), encoding="utf-8", newline="\n")


# ---------------------------------------------------------------------------
# 6. Headless ew4-playthrough.exe Evaluator & Held-Out Validator
# ---------------------------------------------------------------------------

def format_style_weight_arg(seat: int, genome: Sequence[int]) -> str:
    return f"seat-style-weights={seat}:" + ",".join(str(int(v)) for v in genome)


def run_ew4_observe(
    exe: Path,
    assets: Path,
    scenario: str,
    seat: int,
    seed: int,
    rounds: int,
    out_dir: Path,
    tuning: str,
    rules: str = "steady",
    victory: str = "objectives",
) -> Dict[str, Any]:
    if not (out_dir / "rounds.tsv").is_file():
        cmd = [
            str(exe), "observe", str(assets), scenario, str(seat), str(seed),
            "enhanced", "enhanced", rules, victory, str(rounds), str(out_dir), tuning,
        ]
        proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
        if proc.returncode != 0:
            raise RuntimeError(f"ew4-playthrough observe failed ({proc.returncode}): {proc.stderr[-500:]}")
    return extract_run_metrics(out_dir, seat)


def make_ew4_evaluator(
    exe: Path,
    assets: Path,
    scenario: str,
    seat: int,
    seeds: Sequence[int],
    rounds: int,
    runs_root: Path,
    baseline_scores: Sequence[float],
) -> Callable[[List[int], int], Tuple[List[float], float, Dict[str, Any]]]:
    def evaluate(genome: List[int], eval_id: int) -> Tuple[List[float], float, Dict[str, Any]]:
        tuning = format_style_weight_arg(seat, genome)
        scores: List[float] = []
        bds: List[List[float]] = []
        for s in seeds:
            rdir = runs_root / f"eval_{eval_id:05d}_seed_{s}"
            m = run_ew4_observe(exe, assets, scenario, seat, s, rounds, rdir, tuning)
            scores.append(m["score"])
            bds.append(m["bd"])
        mean_bd = [sum(b[k] for b in bds) / len(bds) for k in range(3)]
        cvar = compute_cvar_fitness(scores, baseline_scores)
        return mean_bd, cvar["fitness"], {"seed_scores": scores, "cvar": cvar}
    return evaluate


def run_heldout_validation(
    archive: MapElitesArchive,
    exe: Path,
    assets: Path,
    scenario: str,
    seat: int,
    val_seeds: Sequence[int],
    rounds: int,
    out_dir: Path,
    max_workers: int = 4,
) -> Dict[str, Any]:
    extracted = extract_quadrant_archetypes(archive)
    val_runs = out_dir / "validation_runs"
    val_runs.mkdir(parents=True, exist_ok=True)

    # Evaluate balanced baseline on held-out seeds
    base_scores: List[float] = []
    base_bds: List[List[float]] = []
    with ThreadPoolExecutor(max_workers=max_workers) as pool:
        futs = [
            pool.submit(
                run_ew4_observe, exe, assets, scenario, seat, s, rounds,
                val_runs / f"balanced_seed_{s}", format_style_weight_arg(seat, BALANCED_WEIGHTS),
            )
            for s in val_seeds
        ]
        for fut in futs:
            m = fut.result()
            base_scores.append(m["score"])
            base_bds.append(m["bd"])

    val_results: Dict[str, Any] = {
        "val_seeds": list(val_seeds),
        "balanced_mean_score": sum(base_scores) / len(base_scores),
        "balanced_mean_bd": [sum(b[k] for b in base_bds) / len(base_bds) for k in range(3)],
        "archetypes": {},
    }
    for name, info in extracted["archetypes"].items():
        genome = info["genome"]
        scores: List[float] = []
        bds: List[List[float]] = []
        with ThreadPoolExecutor(max_workers=max_workers) as pool:
            futs = [
                pool.submit(
                    run_ew4_observe, exe, assets, scenario, seat, s, rounds,
                    val_runs / f"{name}_seed_{s}", format_style_weight_arg(seat, genome),
                )
                for s in val_seeds
            ]
            for fut in futs:
                m = fut.result()
                scores.append(m["score"])
                bds.append(m["bd"])
        mean_bd = [sum(b[k] for b in bds) / len(bds) for k in range(3)]
        cvar = compute_cvar_fitness(scores, base_scores)
        bd_drift = _bd_dist_2d(info["bd"], mean_bd)
        val_results["archetypes"][name] = {
            "genome": genome,
            "train_bd": info["bd"],
            "val_bd": mean_bd,
            "bd_drift_2d": bd_drift,
            "train_fitness": info["fitness"],
            "val_cvar": cvar,
        }
    return val_results


# ---------------------------------------------------------------------------
# 7. Fast Synthetic Multi-Modal + Real-Log --self-test Suite
# ---------------------------------------------------------------------------

def _synthetic_doctrine_evaluator(seeds: Sequence[int]) -> Callable[[List[int], int], Tuple[List[float], float, Dict[str, Any]]]:
    """Synthetic multi-modal landscape mapping 8D weights [40, 200]^8 -> (BD1, BD2, BD3) + CVaR fitness."""
    def _eval_single_seed(g: Sequence[int], s: int) -> Tuple[List[float], float]:
        # Normalize weights [25, 200] to roughly [-1, 1] using DoctrineWeightProfile order:
        # 0:offense_tempo, 1:depth_defense, 2:siege_concentration, 3:amphibious_projection,
        # 4:coalition_aid_priority, 5:economic_development, 6:reserve_retention, 7:flank_maneuver
        u = [(v - 112.5) / 87.5 for v in g]
        # Phenotypic BDs smoothly cover full [0, 1]^3 with realistic coupling
        bd1 = _clamp01(0.5 + 0.42 * (0.55 * u[0] + 0.30 * u[2] - 0.35 * u[1] - 0.20 * u[6]))
        bd2 = _clamp01(0.5 + 0.45 * (0.50 * u[3] + 0.35 * u[4] + 0.15 * u[7] - 0.10 * u[2]))
        bd3 = _clamp01(0.5 + 0.44 * (0.65 * u[5] + 0.25 * u[4] - 0.20 * u[2]))

        # Four distinct competitive doctrine optima across the 4 (BD1, BD2) quadrants
        modes = [
            (0.82, 0.18, 0.40, 1.35),  # continental_push
            (0.18, 0.20, 0.65, 1.30),  # defensive_depth
            (0.80, 0.82, 0.45, 1.32),  # maritime_flank
            (0.22, 0.80, 0.72, 1.28),  # coalition_support
        ]
        peak = max(
            amp * math.exp(-((bd1 - m1) ** 2 + (bd2 - m2) ** 2 + 0.25 * (bd3 - m3) ** 2) / 0.14)
            for m1, m2, m3, amp in modes
        )
        # Mild synergy & seed-specific tactical variance (punishes extreme brittle allocations)
        brittle_pen = 0.08 * sum(max(0.0, abs(x) - 0.85) ** 2 for x in u)
        rng = random.Random(s * 10007 + sum(int(g[k]) * (k + 3) for k in range(WEIGHT_DIM)))
        noise = rng.gauss(0.0, 0.05 + 0.05 * max(0.0, u[0] - 0.5))
        score = peak - brittle_pen + noise
        return [bd1, bd2, bd3], score

    base_scores = [_eval_single_seed(BALANCED_WEIGHTS, s)[1] for s in seeds]

    def evaluate(genome: List[int], eval_id: int) -> Tuple[List[float], float, Dict[str, Any]]:
        del eval_id
        scores: List[float] = []
        bds: List[List[float]] = []
        for s in seeds:
            bd, sc = _eval_single_seed(genome, s)
            bds.append(bd)
            scores.append(sc)
        mean_bd = [sum(b[k] for b in bds) / len(bds) for k in range(3)]
        cvar = compute_cvar_fitness(scores, base_scores)
        return mean_bd, cvar["fitness"], {"cvar": cvar}

    return evaluate


def run_self_test(sample_r7_dir: Path = DEFAULT_R7_SAMPLE_DIR) -> int:
    print("=== Running tools/map_elites_doctrines.py --self-test ===")
    seeds = [1805, 1806, 1807, 1808]
    evaluator = _synthetic_doctrine_evaluator(seeds)

    with tempfile.TemporaryDirectory(prefix="ew4_me_selftest_") as tmpdir:
        tmp = Path(tmpdir)

        # 1. Test 2D 8x8 Grid MAP-Elites + Iso+LineDD illumination + checkpoint resume
        arch2d = MapElitesArchive(mode="grid2d", grid_bins=8, qd_offset=-2.0)
        ckpt_path = tmp / "archive_2d.json"
        run_map_elites(
            evaluator, arch2d, n_init=20, n_generations=18, batch_size=24,
            seed=1805, checkpoint_path=ckpt_path,
        )
        # Verify strict QD-Score monotonicity across generations
        for i in range(1, len(arch2d.history)):
            assert arch2d.history[i]["qd_score"] >= arch2d.history[i - 1]["qd_score"] - 1e-12, (
                f"QD-Score not monotonic at gen {i}: {arch2d.history[i - 1]['qd_score']} -> {arch2d.history[i]['qd_score']}"
            )
        init_cov = arch2d.history[0]["coverage"]
        final_cov = arch2d.history[-1]["coverage"]
        assert final_cov > init_cov and final_cov >= 0.55, (
            f"2D archive coverage did not grow sufficiently: {init_cov:.3f} -> {final_cov:.3f}"
        )

        # Verify checkpoint reload + seamless resume
        reloaded = MapElitesArchive.load(ckpt_path)
        assert reloaded.metrics()["filled"] == arch2d.metrics()["filled"]
        assert abs(reloaded.metrics()["qd_score"] - arch2d.metrics()["qd_score"]) < 1e-12
        run_map_elites(evaluator, reloaded, n_init=0, n_generations=4, batch_size=16, seed=1805, checkpoint_path=ckpt_path)
        assert reloaded.metrics()["qd_score"] >= arch2d.metrics()["qd_score"] - 1e-12

        # Verify quadrant archetype extraction & separation >= 0.20
        extracted = extract_quadrant_archetypes(reloaded, min_bd_dist=0.20)
        assert extracted["meets_separation_gate"], (
            f"Archetype separation gate failed: min_dist={extracted['min_pairwise_bd_distance']:.3f}"
        )
        assert len(extracted["archetypes"]) == 4

        # Verify C++ preset emission
        presets_inl = tmp / "doctrine_presets.inl"
        emit_cpp_presets(presets_inl, extracted, {"mode": "grid2d", **reloaded.metrics()})
        preset_text = presets_inl.read_text(encoding="utf-8")
        for arch_name in ("balanced", "continental_push", "defensive_depth", "maritime_flank", "coalition_support"):
            assert f'"{arch_name}"' in preset_text

        print(
            f"[PASS] 2D 8x8 MAP-Elites + Iso+LineDD: coverage {init_cov:.2%} -> {reloaded.metrics()['coverage']:.2%} "
            f"(filled {reloaded.metrics()['filled']}/64), QD-Score={reloaded.metrics()['qd_score']:.2f}, "
            f"min_archetype_BD_sep={extracted['min_pairwise_bd_distance']:.3f} >= 0.20"
        )

        # 2. Test 3D K=64 CVT-MAP-Elites archive
        arch3d = MapElitesArchive(mode="cvt3d", cvt_k=64, qd_offset=-2.0)
        run_map_elites(evaluator, arch3d, n_init=24, n_generations=15, batch_size=24, seed=1806)
        for i in range(1, len(arch3d.history)):
            assert arch3d.history[i]["qd_score"] >= arch3d.history[i - 1]["qd_score"] - 1e-12
        assert arch3d.metrics()["coverage"] > arch3d.history[0]["coverage"]
        assert arch3d.metrics()["filled"] >= 20
        print(
            f"[PASS] 3D K=64 CVT-MAP-Elites: coverage {arch3d.history[0]['coverage']:.2%} -> "
            f"{arch3d.metrics()['coverage']:.2%} (filled {arch3d.metrics()['filled']}/64), "
            f"QD-Score={arch3d.metrics()['qd_score']:.2f}"
        )

    # 3. Real-log parsing check against R7 seed_1805 folder
    if sample_r7_dir.is_dir() and (sample_r7_dir / "rounds.tsv").is_file():
        m_fra = extract_run_metrics(sample_r7_dir, seat=0)
        m_gbr = extract_run_metrics(sample_r7_dir, seat=1)
        m_aus = extract_run_metrics(sample_r7_dir, seat=2)
        m_pru = extract_run_metrics(sample_r7_dir, seat=6)
        for m in (m_fra, m_gbr, m_aus, m_pru):
            for v in m["bd"]:
                assert 0.0 <= v <= 1.0 and math.isfinite(v), f"Invalid BD in real log: {m}"
            assert math.isfinite(m["score"]), f"Non-finite score in real log: {m}"
        # Britain (maritime empire, 12.8 ships avg, 8.8 directives) must exceed Austria (continental, 0.1 ships) on BD2!
        assert m_gbr["bd2_maritime_coalition"] > m_aus["bd2_maritime_coalition"] + 0.20, (
            f"Expected GBR BD2 > AUS BD2 + 0.20, got GBR={m_gbr['bd2_maritime_coalition']:.3f}, AUS={m_aus['bd2_maritime_coalition']:.3f}"
        )
        print(
            f"[PASS] Real R7 log extraction ({sample_r7_dir.name}): "
            f"fra BD=({m_fra['bd'][0]:.3f},{m_fra['bd'][1]:.3f},{m_fra['bd'][2]:.3f}) J={m_fra['score']:+.3f} | "
            f"gbr BD=({m_gbr['bd'][0]:.3f},{m_gbr['bd'][1]:.3f},{m_gbr['bd'][2]:.3f}) J={m_gbr['score']:+.3f} | "
            f"aus BD=({m_aus['bd'][0]:.3f},{m_aus['bd'][1]:.3f},{m_aus['bd'][2]:.3f}) J={m_aus['score']:+.3f} | "
            f"pru BD=({m_pru['bd'][0]:.3f},{m_pru['bd'][1]:.3f},{m_pru['bd'][2]:.3f}) J={m_pru['score']:+.3f}"
        )
    else:
        print(f"[WARN] Sample R7 directory not found ({sample_r7_dir}); skipped real-log check.")

    print("[PASS] ALL map_elites_doctrines.py self-tests PASSED!")
    return 0


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Offline MAP-Elites Quality-Diversity Doctrine Solver")
    parser.add_argument("--self-test", action="store_true", help="Run synthetic + real-log self-test suite")
    parser.add_argument("--sample-r7-dir", type=Path, default=DEFAULT_R7_SAMPLE_DIR)
    parser.add_argument("--run", action="store_true", help="Run MAP-Elites illumination over ew4-playthrough.exe")
    parser.add_argument("--validate", action="store_true", help="Validate extracted archetypes on held-out seeds")
    parser.add_argument("--archive", type=Path, help="Existing archive.json for --validate or --resume")
    parser.add_argument("--resume", action="store_true", help="Resume from <output-dir>/archive.json if present")
    parser.add_argument("--exe", type=Path, help="Path to ew4-playthrough.exe")
    parser.add_argument("--assets", type=Path, help="Path to EW4 assets directory")
    parser.add_argument("--scenario", default="world1805.btl")
    parser.add_argument("--seat", type=int, default=0)
    parser.add_argument("--seeds", default="1805,1806,1807,1808")
    parser.add_argument("--val-seeds", default="1821,1822,1823,1824")
    parser.add_argument("--rounds", type=int, default=20)
    parser.add_argument("--archive-mode", choices=("grid2d", "cvt3d"), default="grid2d")
    parser.add_argument("--grid-bins", type=int, default=8)
    parser.add_argument("--cvt-k", type=int, default=64)
    parser.add_argument("--n-init", type=int, default=16)
    parser.add_argument("--generations", type=int, default=12)
    parser.add_argument("--batch-size", type=int, default=8)
    parser.add_argument("--workers", type=int, default=4)
    parser.add_argument("--seed", type=int, default=1805)
    parser.add_argument("--output-dir", type=Path, help="Directory for archive.json, runs, and reports")
    parser.add_argument("--emit-cpp-presets", type=Path, help="Optional C++20 preset output path")
    args = parser.parse_args(argv)

    if args.self_test:
        return run_self_test(args.sample_r7_dir)

    if args.validate:
        if not args.archive or not args.exe or not args.assets or not args.output_dir:
            parser.error("--validate requires --archive, --exe, --assets, and --output-dir")
        arch = MapElitesArchive.load(args.archive)
        val_seeds = [int(s.strip()) for s in args.val_seeds.split(",") if s.strip()]
        args.output_dir.mkdir(parents=True, exist_ok=True)
        res = run_heldout_validation(
            arch, args.exe, args.assets, args.scenario, args.seat, val_seeds, args.rounds, args.output_dir, args.workers
        )
        out_file = args.output_dir / "validation_report.json"
        out_file.write_text(json.dumps(res, indent=2), encoding="utf-8")
        print(f"Saved held-out validation report to {out_file}")
        return 0

    if args.run:
        if not args.exe or not args.assets or not args.output_dir:
            parser.error("--run requires --exe, --assets, and --output-dir")
        seeds = [int(s.strip()) for s in args.seeds.split(",") if s.strip()]
        args.output_dir.mkdir(parents=True, exist_ok=True)
        ckpt = args.output_dir / "archive.json"
        runs_root = args.output_dir / "runs"
        runs_root.mkdir(parents=True, exist_ok=True)

        # Evaluate neutral balanced baseline on identical Common Random Numbers seeds
        base_scores: List[float] = []
        with ThreadPoolExecutor(max_workers=args.workers) as pool:
            futs = [
                pool.submit(
                    run_ew4_observe, args.exe, args.assets, args.scenario, args.seat, s, args.rounds,
                    runs_root / f"baseline_seed_{s}", format_style_weight_arg(args.seat, BALANCED_WEIGHTS),
                )
                for s in seeds
            ]
            for fut in futs:
                base_scores.append(fut.result()["score"])

        if args.resume and ckpt.is_file():
            arch = MapElitesArchive.load(ckpt)
        else:
            arch = MapElitesArchive(mode=args.archive_mode, grid_bins=args.grid_bins, cvt_k=args.cvt_k)

        evaluator = make_ew4_evaluator(
            args.exe, args.assets, args.scenario, args.seat, seeds, args.rounds, runs_root, base_scores
        )
        run_map_elites(
            evaluator, arch, n_init=args.n_init, n_generations=args.generations,
            batch_size=args.batch_size, seed=args.seed, checkpoint_path=ckpt, max_workers=args.workers,
        )
        extracted = extract_quadrant_archetypes(arch)
        (args.output_dir / "archetypes.json").write_text(json.dumps(extracted, indent=2), encoding="utf-8")
        if args.emit_cpp_presets:
            emit_cpp_presets(args.emit_cpp_presets, extracted, {"mode": arch.mode, **arch.metrics()})
        print(f"MAP-Elites complete: {arch.metrics()} | min_archetype_BD_sep={extracted['min_pairwise_bd_distance']:.3f}")
        return 0

    parser.print_help()
    return 1


if __name__ == "__main__":
    sys.exit(main())
