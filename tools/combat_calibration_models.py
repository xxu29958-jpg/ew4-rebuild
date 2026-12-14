"""1805 observation schema and compatibility API for the portable fitting library."""
from __future__ import annotations

from collections import Counter
from pathlib import Path
from typing import Any, Dict, Iterable, List, Optional, Sequence, Tuple

if __package__:
    from .strategy_lab import bayesian as _bayes
    from .strategy_lab.observations import observations
else:
    from strategy_lab import bayesian as _bayes
    from strategy_lab.observations import observations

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


MISSION = {"advance": (1, 0, 0), "defend": (0, 1, 0), "withdraw": (0, 0, 1),
           "regroup": (0, 0, 1), "restore_supply": (0, 0, 1)}
KEY = ("scenario", "seed", "round", "horizon", "country", "sector", "subfront_idx", "is_counterfactual")
METADATA = ("scenario", "seed", "round", "horizon", "country", "region_group", "sector",
            "subfront_idx", "is_counterfactual", "action_type", "own_str_t0", "enemy_str_t0",
            "target_tile", "key_city_tile")
OUTCOMES = ("friendly_attrition_frac", "enemy_attrition_frac", "siege_capture_binary",
            "front_hold_binary", "withdrawal_survival_frac", "net_city_delta",
            "lanch_p_cap", "lanch_p_hold", "lanch_own_loss", "lanch_foe_loss")
ENDPOINT = ("primary_subfront", "observed_until", "terminal")
LEGACY_FIELDS = (*METADATA, *FEATURE_NAMES, *OUTCOMES)
HARVEST_FIELDS = (*LEGACY_FIELDS, *ENDPOINT)
HARVEST_SCHEMA = "1805.2.primary"
FLAGS = FEATURE_NAMES[21:24]
INTEGERS = (*KEY[1:], "target_tile", "key_city_tile", *FLAGS, *OUTCOMES[2:4], "net_city_delta", *ENDPOINT)
MEASUREMENTS = ("own_str_t0", "enemy_str_t0", *[f for f in FEATURE_NAMES if f not in FLAGS],
                *OUTCOMES[:2], OUTCOMES[4], *OUTCOMES[6:])


def _records(data: bytes):
    rows = observations(data, HARVEST_FIELDS, LEGACY_FIELDS, key=KEY, integers=INTEGERS, measurements=MEASUREMENTS)
    axes = {}
    for line, r in enumerate(rows, 2):
        cf = r["is_counterfactual"]
        if (cf not in (0, 1) or r["subfront_idx"] not in (0, 1) or r["action_type"] not in MISSION
                or not 0 <= r["seed"] < 2**32 or r["round"] < 1 or not 1 <= r["horizon"] <= 12):
            raise ValueError(f"invalid observation identity at row {line}")
        if any(r[k] not in (-1, 0, 1) for _, k, _ in BINARY_HEADS):
            raise ValueError(f"invalid binary target at row {line}")
        if (any(r[k] != -1 and not 0 <= r[k] <= 1 for _, k, _ in CONTINUOUS_HEADS)
                or any(not 0 <= r[k] <= 1 for k in OUTCOMES[6:])):
            raise ValueError(f"invalid fraction at row {line}")
        if "primary_subfront" in r:
            elapsed = r["observed_until"] - r["round"]
            if (r["terminal"] not in (0, 1) or not 0 <= elapsed <= r["horizon"]
                    or (not r["terminal"] and elapsed != r["horizon"])):
                raise ValueError(f"invalid observation endpoint at row {line}")
            sector = tuple(r[k] for k in KEY if k != "subfront_idx")
            axis = r["primary_subfront"]
            if axis not in (0, 1) or axes.setdefault(sector, axis) != axis:
                raise ValueError(f"invalid primary at row {line}")
        issues = []
        if tuple(r[k] for k in FLAGS) != MISSION[r["action_type"]]:
            issues.append("mission mismatch")
        if cf and "primary_subfront" not in r:
            issues.append("uncertified legacy intervention")
        elif cf and r["primary_subfront"] != r["subfront_idx"]:
            issues.append("wrong intervention axis")
        yield line, r, issues


def audit_harvest(data: bytes):
    """Count inconsistencies without producing rows accepted by the fitter."""
    counts = Counter()
    for _, r, issues in _records(data):
        origin = "intervention" if r["is_counterfactual"] else "natural"
        counts[origin] += 1
        counts.update(origin + "/" + issue for issue in issues)
        if "observed_until" not in r:
            counts["unknown endpoint"] += 1
        elif r["observed_until"] < r["round"] + r["horizon"]:
            counts["early terminal"] += 1
    return dict(counts)


def parse_harvest(data: bytes) -> List[Dict[str, Any]]:
    rows = []
    for line, r, issues in _records(data):
        if issues:
            raise ValueError(f"row {line}: {', '.join(issues)}. Use --audit-harvest for historical data.")
        r["features"] = [float(r.pop(k)) for k in FEATURE_NAMES]
        r["lanch_withdraw_surv"] = 1.0 - r["lanch_own_loss"]
        rows.append(r)
    return rows


def load_harvest_tsv(path: Path) -> List[Dict[str, Any]]:
    return parse_harvest(path.read_bytes())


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
