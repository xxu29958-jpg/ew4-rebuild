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
import hashlib
import json
import math
import random
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Dict, Iterable, List, Optional, Sequence, Tuple

if __package__:
    from .strategy_lab import calibration, deployment
    from .strategy_lab.artifacts import fingerprint
    from . import combat_calibration_models as harvest
    from .strategy_lab.cpp_export import fmt_f32, format_cpp_array, head_assignments
else:
    from strategy_lab import calibration, deployment
    from strategy_lab.artifacts import fingerprint
    import combat_calibration_models as harvest
    from strategy_lab.cpp_export import fmt_f32, format_cpp_array, head_assignments


if __package__:
    from .combat_calibration_models import (
        FEATURE_COUNT, DESIGN_DIM, PACKED_CHOL_LEN, FEATURE_NAMES, LEGACY_NO_SCSA_FEATURES,
        LANCHESTER_SMOOTH_FEATURES, DEFAULT_REGIONS, DEFAULT_LAMBDA_GRID, BINARY_HEADS,
        CONTINUOUS_HEADS, Z_90_TWO_SIDED, PI_OVER_8, sigmoid, log1pexp, dot, cholesky_decompose,
        solve_cholesky, invert_spd_from_cholesky, pack_lower_triangular,
        packed_cholesky_quadform, expand_subset_model, load_harvest_tsv,
        split_seeds_zero_leakage, filter_rows_by_seeds, fit_standardizer, build_design_matrix,
        LaplaceLogisticModel, EmpiricalBayesRidgeModel, fit_laplace_logistic_single,
        fit_temperature_1d, fit_laplace_logistic_tuned, fit_empirical_bayes_ridge, compute_auroc,
        evaluate_binary_metrics, evaluate_continuous_metrics,
    )
else:
    from combat_calibration_models import (
        FEATURE_COUNT, DESIGN_DIM, PACKED_CHOL_LEN, FEATURE_NAMES, LEGACY_NO_SCSA_FEATURES,
        LANCHESTER_SMOOTH_FEATURES, DEFAULT_REGIONS, DEFAULT_LAMBDA_GRID, BINARY_HEADS,
        CONTINUOUS_HEADS, Z_90_TWO_SIDED, PI_OVER_8, sigmoid, log1pexp, dot, cholesky_decompose,
        solve_cholesky, invert_spd_from_cholesky, pack_lower_triangular,
        packed_cholesky_quadform, expand_subset_model, load_harvest_tsv,
        split_seeds_zero_leakage, filter_rows_by_seeds, fit_standardizer, build_design_matrix,
        LaplaceLogisticModel, EmpiricalBayesRidgeModel, fit_laplace_logistic_single,
        fit_temperature_1d, fit_laplace_logistic_tuned, fit_empirical_bayes_ridge, compute_auroc,
        evaluate_binary_metrics, evaluate_continuous_metrics,
    )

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

TASK = calibration.Task(FEATURE_NAMES, BINARY_HEADS, CONTINUOUS_HEADS, MODEL_SPECS,
                        deploy="bayesian_scsa_full", group="seed")


def train_and_evaluate_split(
    train_rows: Sequence[Dict[str, Any]],
    val_rows: Sequence[Dict[str, Any]],
    test_rows: Sequence[Dict[str, Any]],
    lambda_grid: Sequence[float] = DEFAULT_LAMBDA_GRID,
    temp_ece_threshold: float = 0.02,
    min_rows_per_head: int = 10,
) -> Tuple[Dict[str, Any], Dict[str, Any], Tuple[List[float], List[float]]]:
    """Fit all 4 models on (train, val) and evaluate on test. Returns (metrics, full_models, standardizer)."""
    return calibration.holdout(
        TASK, train_rows, val_rows, test_rows, lambda_grid=lambda_grid,
        temp_ece_threshold=temp_ece_threshold, min_rows_per_head=min_rows_per_head,
    )


def run_lro_cv(
    rows: Sequence[Dict[str, Any]],
    lambda_grid: Sequence[float] = DEFAULT_LAMBDA_GRID,
    temp_ece_threshold: float = 0.02,
    min_rows_per_head: int = 10,
) -> Dict[str, Any]:
    """Leave one region out. Independent seed holdout is reported separately."""
    regions, aggregate, folds = calibration.leave_domain_out(
        TASK, rows, domain="region_group", priority=DEFAULT_REGIONS,
        split_seed=lambda region: 1805 + len(region) * 31, lambda_grid=lambda_grid,
        temp_ece_threshold=temp_ece_threshold, min_rows_per_head=min_rows_per_head,
    )
    return {"regions": regions, "aggregate": aggregate, "per_region": folds}


def emit_cpp_inl(
    out_path: Path,
    standardizer: Tuple[List[float], List[float]],
    full_models: Dict[str, Any],
    provenance: Dict[str, Any],
) -> None:
    """Emit warning-free C++20 `.inl` populating `CalibratedCombatModel`."""
    means, stds = standardizer
    if len(means) != FEATURE_COUNT or len(stds) != FEATURE_COUNT:
        raise ValueError("invalid combat feature dimensions")

    holdout = provenance.get("holdout_full_summary", {})
    lines = [
        "// AUTO-GENERATED by tools/calibrate_combat_model.py (Stanescu & Buro AIIDE 2013 + MacKay 1992).",
        "// DO NOT EDIT BY HAND. Re-generate from zero-leakage harvested TSV.",
        f"// fit_sha256={provenance.get('fit_sha256', 'not-recorded')} "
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
        *(head_assignments(name, full_models.get(name), DESIGN_DIM, binary=True) for name, _, _ in BINARY_HEADS),
        *(head_assignments(name, full_models.get(name), DESIGN_DIM, binary=False) for name, _, _ in CONTINUOUS_HEADS),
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


def render_markdown_report(holdout_metrics: Dict[str, Any], lro_cv: Optional[Dict[str, Any]]) -> str:
    lines: List[str] = []
    sections = [("Holdout Test (Zero-Leakage Seed Split)", holdout_metrics)]
    if lro_cv is not None:
        sections.append(("5-Fold Leave-Region-Out CV (OOF)", lro_cv["aggregate"]))
    for title, block in sections:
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

    header = harvest.HARVEST_FIELDS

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
                    "world1805", seed, 2 + r_idx, 3, s_idx % 9, region,
                    r_idx % 12, 0, 0, ("advance", "defend", "withdraw")[mission_id],
                    round(1200.0 * math.exp(0.3 * feats[0]), 1), 1200.0,
                    1000 + r_idx, 1000 + r_idx,
                    *(f"{v:.6f}" for v in feats),
                    f"{own_loss:.6f}", f"{foe_loss:.6f}",
                    y_cap, y_hold,
                    f"{wdr_surv:.6f}" if wdr_surv >= 0.0 else "-1.0",
                    1 if y_cap == 1 else (-1 if y_hold == 0 else 0),
                    f"{lanch_p_cap:.6f}", f"{lanch_p_hold:.6f}",
                    f"{lanch_own:.6f}", f"{lanch_foe:.6f}", 0, 5 + r_idx, 0,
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
    parser.add_argument("--audit-harvest", action="store_true", help="Audit current or legacy observations without fitting")
    parser.add_argument("--crossed-regions", action="store_true",
                        help="Replace region-only CV with disjoint seed and region holdouts")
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

    if args.crossed_regions and (args.audit_harvest or args.self_test):
        parser.error("--crossed-regions requires fitting observed data")
    if args.audit_harvest:
        if args.self_test or not args.input or args.output_dir or args.emit_cpp_inl:
            parser.error("--audit-harvest requires --input and does not train or write a model")
        data = args.input.read_bytes()
        print(json.dumps(dict(input_sha256=hashlib.sha256(data).hexdigest(), counts=harvest.audit_harvest(data)),
                         sort_keys=True))
        return 0
    if args.self_test:
        return run_self_test()

    if not args.input or not args.output_dir:
        parser.error("--input and --output-dir are required unless --self-test is set")

    lambda_grid = [float(x.strip()) for x in args.lambda_grid.split(",") if x.strip()]
    data = args.input.read_bytes()
    try:
        rows = harvest.parse_harvest(data)
    except ValueError as error:
        parser.error(str(error))
    schema = harvest.HARVEST_SCHEMA if "primary_subfront" in rows[0] else "1805.1.natural"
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
    lro_cv = None if args.crossed_regions else run_lro_cv(
        rows,
        lambda_grid=lambda_grid,
        temp_ece_threshold=args.temp_ece_threshold,
        min_rows_per_head=args.min_rows_per_head,
    )

    def _head_metric(head: str, key: str) -> str:
        m = holdout_metrics.get("bayesian_scsa_full", {}).get(head, {})
        return _fmt_opt(m.get(key))

    provenance = {
        "input_sha256": hashlib.sha256(data).hexdigest(),
        "observation_schema": schema,
        "fit_sha256": fingerprint([schema, FEATURE_NAMES, tr_rows, va_rows]),
        "min_rows_per_head": args.min_rows_per_head,
        "early_terminal": sum(r.get("observed_until", math.inf) < r["round"] + r["horizon"] for r in rows),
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
        "deployment_holdout": deployment.check_holdout(TASK, full_models, standardizer, te_rows),
        "provenance": provenance,
        "holdout_metrics": holdout_metrics,
        "lro_cv": lro_cv,
    }
    if args.crossed_regions:
        report["support"] = dict(zip(("train", "validation", "test"),
                                     calibration.label_support(TASK, tr_rows, va_rows, te_rows)))
        report["crossed_regions"] = calibration.crossed_holdout(
            TASK, tr_rows, va_rows, te_rows, domain="region_group", levels=DEFAULT_REGIONS,
            lambda_grid=lambda_grid, temp_ece_threshold=args.temp_ece_threshold,
            min_rows_per_head=args.min_rows_per_head)
    (args.output_dir / "calibration_report.json").write_text(
        json.dumps(report, indent=2, ensure_ascii=False), encoding="utf-8"
    )

    model_json = {
        "schema_version": 1,
        "observation_schema": schema,
        "fit_sha256": provenance["fit_sha256"],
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
    if args.crossed_regions:
        md += "\n### Unseen regions on unseen campaigns (full design)\n\n"
        md += "Region-only CV was omitted to keep test campaigns out of every fit.\n\n"
        md += "| Region | Target | Labels | Campaigns | Positives | Brier or RMSE |\n"
        md += "|---|---|---:|---:|---:|---:|\n"
        for region, fold in report["crossed_regions"].items():
            for name, counts in fold["test"]["heads"].items():
                scores = fold.get("scores", {}).get(name, {})
                metric = scores.get("brier", scores.get("rmse"))
                md += (f"| {region} | {name} | {counts['rows']} | {counts['groups']} "
                       f"| {counts.get('positives', '-')} | {_fmt_opt(metric)} |\n")
    (args.output_dir / "calibration_report.md").write_text(md, encoding="utf-8")
    print(md)

    if args.emit_cpp_inl:
        emit_cpp_inl(args.emit_cpp_inl, standardizer, full_models, provenance)
        print(f"Emitted C++20 weights: {args.emit_cpp_inl}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
