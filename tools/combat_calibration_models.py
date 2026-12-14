"""1805 observation schema and compatibility API for the portable fitting library."""
from __future__ import annotations

import csv
from pathlib import Path
from typing import Any, Dict, Iterable, List, Optional, Sequence, Tuple

if __package__:
    from .strategy_lab import bayesian as _bayes
else:
    from strategy_lab import bayesian as _bayes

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
BINARY_HEADS: Tuple[Tuple[str, str, str], ...] = (
    ("siege_capture", "siege_capture_binary", "lanch_p_cap"),
    ("front_hold", "front_hold_binary", "lanch_p_hold"),
)
CONTINUOUS_HEADS: Tuple[Tuple[str, str, str], ...] = (
    ("friendly_attrition", "friendly_attrition_frac", "lanch_own_loss"),
    ("enemy_attrition", "enemy_attrition_frac", "lanch_foe_loss"),
    ("withdrawal_survival", "withdrawal_survival_frac", "lanch_withdraw_surv"),
)

# Retain the names used by calibration scripts and notebooks.
DEFAULT_LAMBDA_GRID = _bayes.DEFAULT_LAMBDA_GRID
Z_90_TWO_SIDED = _bayes.Z_90_TWO_SIDED
PI_OVER_8 = _bayes.PI_OVER_8
sigmoid = _bayes.sigmoid
log1pexp = _bayes.log1pexp
dot = _bayes.dot
cholesky_decompose = _bayes.cholesky_decompose
solve_cholesky = _bayes.solve_cholesky
invert_spd_from_cholesky = _bayes.invert_spd_from_cholesky
pack_lower_triangular = _bayes.pack_lower_triangular
packed_cholesky_quadform = _bayes.packed_cholesky_quadform
fit_standardizer = _bayes.fit_standardizer
build_design_matrix = _bayes.build_design_matrix
LaplaceLogisticModel = _bayes.LaplaceLogisticModel
EmpiricalBayesRidgeModel = _bayes.EmpiricalBayesRidgeModel
fit_laplace_logistic_single = _bayes.fit_laplace_logistic_single
fit_temperature_1d = _bayes.fit_temperature_1d
fit_laplace_logistic_tuned = _bayes.fit_laplace_logistic_tuned
fit_empirical_bayes_ridge = _bayes.fit_empirical_bayes_ridge
compute_auroc = _bayes.compute_auroc
evaluate_binary_metrics = _bayes.evaluate_binary_metrics
evaluate_continuous_metrics = _bayes.evaluate_continuous_metrics


def expand_subset_model(
    sub_w: Sequence[float],
    sub_L_packed: Sequence[float],
    feature_indices: Sequence[int],
    full_dim: int = DESIGN_DIM,
) -> Tuple[List[float], List[float]]:
    return _bayes.expand_subset_model(sub_w, sub_L_packed, feature_indices, full_dim)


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
    return _bayes.split_groups((int(r["seed"]) for r in rows), train_seeds, val_seeds, test_seeds,
                               split_rng_seed=split_rng_seed)


def filter_rows_by_seeds(rows: Sequence[Dict[str, Any]], seeds: Iterable[int]) -> List[Dict[str, Any]]:
    seed_set = set(seeds)
    return [r for r in rows if r["seed"] in seed_set]
