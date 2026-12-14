"""Quality-diversity search on bounded integer vectors. Adapters own priorities and evaluation."""
from __future__ import annotations

import itertools
import json
import math
import random
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from typing import Any, Callable, Dict, Iterable, List, Optional, Sequence, Tuple
from dataclasses import asdict, dataclass
import hashlib
import warnings

from .artifacts import atomic_json


@dataclass(frozen=True)
class Space:
    dimension: int
    lower: int
    upper: int
    initial: tuple[tuple[int, ...], ...] = ()

    def __post_init__(self):
        if self.dimension <= 0 or self.upper < self.lower:
            raise ValueError("invalid integer parameter space")
        for genome in self.initial:
            if len(genome) != self.dimension or any(not self.lower <= x <= self.upper for x in genome):
                raise ValueError("incompatible initial genome")


def _clamp01(x: float) -> float:
    return max(0.0, min(1.0, float(x)))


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

    # Downside losses relative to the supplied baseline (sorted descending)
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
        self._resume = None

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
        # An external insertion breaks the saved generator-to-population correspondence.
        self._resume = None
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
        # Output metrics remain backwards compatible. Only saved restart files need RNG state.
        data = self.to_dict()
        if self._resume is not None:
            data.update(schema_version=2, resume=self._resume, cell_order=list(self.cells))
            data["sha256"] = _digest(data)
        atomic_json(path, data)

    @classmethod
    def load(cls, path: Path) -> "MapElitesArchive":
        data = json.loads(path.read_text(encoding="utf-8"))
        version = data.get("schema_version", 1)
        if version == 2:
            expected = data.pop("sha256", None)
            if expected != _digest(data):
                raise ValueError("damaged MAP-Elites checkpoint")
        elif version != 1:
            raise ValueError("unsupported MAP-Elites checkpoint")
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
        if version == 2:
            order = data["cell_order"]
            if len(order) != len(arch.cells) or set(order) != set(arch.cells):
                raise ValueError("invalid insertion order")
            arch.cells = {k: arch.cells[k] for k in order}
            arch._resume = data["resume"]
            if arch.metrics() != data["summary"]:
                raise ValueError("checkpoint metrics differ from stored archive")
        return arch

    @property
    def experiment(self):
        return self._resume["experiment"] if self._resume else None

    def resume_generator(self, space, seed, experiment):
        for item in self.cells.values():
            genome = item["genome"]
            if len(genome) != space.dimension or any(not space.lower <= x <= space.upper for x in genome):
                raise ValueError("archived genome does not belong to the declared space")
        if self._resume is None:
            if self.history:
                warnings.warn("Legacy archive lacks generator state. Starting a new random stream from saved elites.",
                              RuntimeWarning, stacklevel=2)
            return random.Random(seed + len(self.history) * 997)
        state = self._resume
        if state["seed"] != seed or state["space"] != _digest(asdict(space)) or self.experiment != experiment:
            raise ValueError("different seed, space or experiment")
        version, words, gaussian = state["rng"]
        rng = random.Random(0)
        rng.setstate((version, tuple(words), gaussian))
        return rng


def _digest(data):
    return hashlib.sha256(json.dumps(data, sort_keys=True, separators=(",", ":"),
                                    allow_nan=False).encode()).hexdigest()


# ---------------------------------------------------------------------------
# 3. Iso+LineDD Variation Operator & Latin Hypercube Seeding
# ---------------------------------------------------------------------------

def clip_genome(vec: Sequence[float], lo: int, hi: int) -> List[int]:
    return [max(lo, min(hi, int(round(v)))) for v in vec]


def latin_hypercube_genomes(n: int, rng: random.Random, space: Space) -> List[List[int]]:
    """Stratified Latin Hypercube Sampling over the declared integer space."""
    lo, hi = space.lower, space.upper
    if n <= 0:
        return []
    cols: List[List[float]] = []
    span = hi - lo
    for _ in range(space.dimension):
        perm = list(range(n))
        rng.shuffle(perm)
        col = [lo + ((p + rng.random()) / n) * span for p in perm]
        cols.append(col)
    return [clip_genome([cols[d][i] for d in range(space.dimension)], lo, hi) for i in range(n)]


def iso_linedd_mutate(
    archive: MapElitesArchive,
    rng: random.Random,
    space: Space,
    sigma_iso: float = 12.0,
    sigma_line: float = 0.25,
) -> List[int]:
    """Vassiliades & Mouret (GECCO 2018) Iso+LineDD variation operator."""
    lo, hi = space.lower, space.upper
    elites = list(archive.cells.values())
    if not elites:
        return [rng.randint(lo, hi) for _ in range(space.dimension)]
    p1 = rng.choice(elites)["genome"]
    p2 = rng.choice(elites)["genome"]
    line_coeff = rng.gauss(0.0, sigma_line)
    child = [
        p1[d] + rng.gauss(0.0, sigma_iso) + line_coeff * (p2[d] - p1[d])
        for d in range(space.dimension)
    ]
    return clip_genome(child, lo, hi)


def run_map_elites(
    evaluator: Callable[[List[int], int], Tuple[List[float], float, Dict[str, Any]]],
    archive: MapElitesArchive,
    space: Space,
    n_init: int = 24,
    n_generations: int = 25,
    batch_size: int = 16,
    sigma_iso: float = 14.0,
    sigma_line: float = 0.28,
    seed: int = 1805,
    checkpoint_path: Optional[Path] = None,
    max_workers: int = 1,
    *,
    experiment: Optional[str] = None,
) -> MapElitesArchive:
    """Execute MAP-Elites illumination with Iso+LineDD and optional checkpoint resume."""
    if n_generations < 0 or n_init < 0 or batch_size <= 0 or max_workers < 1:
        raise ValueError("invalid evaluation schedule")
    if experiment is not None and not isinstance(experiment, str):
        raise ValueError("expected a stable experiment identifier")
    rng = archive.resume_generator(space, seed, experiment)
    schedule = [batch_size, sigma_iso, sigma_line]
    if archive._resume is not None and archive._resume["schedule"] != schedule:
        warnings.warn("Resuming with a changed evaluation schedule.", RuntimeWarning, stacklevel=2)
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
                # Evaluate concurrently but commit in proposal order. Cell order is sampled later.
                futures = [(g, pool.submit(evaluator, g, eid)) for g, eid in indexed]
                for g, fut in futures:
                    bd, fit, meta = fut.result()
                    results.append((g, bd, fit, meta))
        return results

    def commit_generation(gen, genomes):
        results = _eval_batch(genomes)
        # A failed or malformed batch must not partially advance the next checkpoint.
        for g, bd, fit, _ in results:
            if (len(g) != space.dimension or any(not space.lower <= x <= space.upper for x in g)
                    or len(bd) < (2 if archive.mode == "grid2d" else 3)
                    or not all(map(math.isfinite, (*bd, fit)))):
                raise ValueError("invalid proposal, behavior descriptor or fitness")
        added = sum(archive.add(*result) for result in results)
        archive.record_generation(gen, added)
        archive._resume = dict(rng=rng.getstate(), seed=seed, space=_digest(asdict(space)),
                               experiment=experiment, schedule=schedule)
        if checkpoint_path is not None:
            archive.save(checkpoint_path)

    if not archive.cells and not archive.history:
        n_lhs = max(0, n_init - len(space.initial))
        init_genomes = [list(g) for g in space.initial[:n_init]] + latin_hypercube_genomes(n_lhs, rng, space)
        commit_generation(0, init_genomes)

    start_gen = len(archive.history)
    for gen in range(start_gen, start_gen + n_generations):
        children = [
            iso_linedd_mutate(archive, rng, space, sigma_iso=sigma_iso, sigma_line=sigma_line)
            for _ in range(batch_size)
        ]
        commit_generation(gen, children)

    return archive


def _bd_dist_2d(a: Sequence[float], b: Sequence[float]) -> float:
    return math.hypot(a[0] - b[0], a[1] - b[1])


def extract_quadrant_archetypes(
    archive: MapElitesArchive,
    archetype_targets: Sequence[tuple],
    min_bd_dist: float = 0.20,
    top_k_per_quad: int = 8,
) -> Dict[str, Any]:
    """Choose diverse representatives for arbitrary target regions in two descriptor axes."""
    count = len(archetype_targets)
    if count < 2 or top_k_per_quad < 1:
        raise ValueError("need at least two targets and a positive shortlist")
    elites = list(archive.cells.values())
    if not elites:
        raise ValueError("Cannot extract archetypes from an empty archive")

    cand_lists: List[List[Dict[str, Any]]] = []
    for name, ideal, ((xlo, xhi), (ylo, yhi)) in archetype_targets:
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
        for i in range(count):
            for j in range(i + 1, count):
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
            combo[i]["fitness"] - 0.20 * _bd_dist_2d(combo[i]["bd"], archetype_targets[i][1])
            for i in range(count)
        )
        if obj > best_obj:
            best_obj = obj
            best_combo = combo

    if best_combo is None:
        # Relax gracefully by picking maximum-separation greedy fallback if archive is sparse
        chosen: List[Dict[str, Any]] = []
        for idx, (name, ideal, _) in enumerate(archetype_targets):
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
    names = [q[0] for q in archetype_targets]
    for i in range(count):
        for j in range(i + 1, count):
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
        for i in range(count)
    }
    return {
        "archetypes": archetypes,
        "pairwise_bd_distances": pairwise,
        "min_pairwise_bd_distance": min_observed,
        "meets_separation_gate": min_observed >= min_bd_dist,
    }
