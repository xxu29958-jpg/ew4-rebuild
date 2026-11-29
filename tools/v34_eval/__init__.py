"""Modularized evaluation package for V3.4 9-Dim Gameplay & 4-Audit Report Generator."""
from __future__ import annotations

import sys as _sys

if _sys.argv and _sys.argv[0].replace("\\", "/").endswith("v34_gameplay_eval.py") and any(
    a == "--longgame-json" or a.startswith("--longgame-json=") for a in _sys.argv[1:]
):
    _new_argv = [_sys.argv[0]]
    _existing = {a.split("=", 1)[0] for a in _sys.argv[1:] if a.startswith("--")}
    _idx = 1
    while _idx < len(_sys.argv):
        _tok = _sys.argv[_idx]
        if _tok == "--longgame-json" and _idx + 1 < len(_sys.argv):
            _val, _idx = _sys.argv[_idx + 1], _idx + 2
        elif _tok.startswith("--longgame-json="):
            _val, _idx = _tok.split("=", 1)[1], _idx + 1
        else:
            _new_argv.append(_tok)
            _idx += 1
            continue
        for _fl in ("--tactical", "--tension", "--war-pacing", "--narrative", "--cognitive"):
            if _fl not in _existing:
                _new_argv.extend((_fl, _val))
    _sys.argv[:] = _new_argv

from .audit_map_elites import (
    _PRODUCER_QUADRANT_ARCHETYPES,
    _elite_rec_matches,
    _recompute_quadrant_archetypes,
    eval_audit_map_elites,
)
from .audits_and_report import (
    _fmt,
    _headline_metric,
    _pick_metric,
    eval_audit_calibration,
    eval_audit_fog,
    eval_audit_symmetry,
    render_markdown_report,
    write_outputs,
)
from .common import (
    DEFAULT_REPO_TOOLS,
    DEFAULT_V34_GATES,
    _CAMPAIGN_LEDGER_FILES,
    _REPORT_OUTPUT_FILENAMES,
    _attach_ledger_flags,
    _case_bool_flag,
    _case_int,
    _discover_observation_dirs,
    _first_existing,
    _fmt_int_safe,
    _folder_campaign_identity_eval,
    _gate,
    _import_world_endgame,
    _is_excluded_output_tree,
    _is_observation_dir,
    _is_report_only_dir,
    _load_or_compute_runs,
    _mean_or_none,
    _median_or_none,
    _num_gate,
    _parse_declared_seeds_eval,
    _parse_metric_num,
    _raw_mean_or_none,
    _raw_median_or_none,
    _read_json,
    _read_json_checked,
    _resolve_json_member_path,
    _rollup_status,
    _round_display_floats,
    _safe_int_ratio,
    _safe_str_val,
    _same_campaign_observation_eval,
    _sanitize_json_value,
    _sanitize_str,
    _strict_float,
    _strict_int,
    _unrounded_we,
)
from .dim1_to_4 import (
    eval_dim1_skill_trace,
    eval_dim2_tactical_diversity,
    eval_dim3_tension_drama,
    eval_dim4_war_pacing,
)
from .dim5_and_recovery_helpers import (
    _compute_blunder_recovery_round_aligned,
    _extract_campaign_record_round_aligned,
    eval_dim5_agency,
)
from .dim6_recovery import eval_dim6_counterplay_and_recovery
from .dim7_replayability import eval_dim7_replayability
from .dim8_to_9 import eval_dim8_emergent_narrative, eval_dim9_cognitive_load
from .pipeline import (
    _compare_exp_payload_identity,
    _exp_values_equal,
    _read_optional_dim_dict,
    _reconcile_experience_metrics_obj,
    evaluate_all,
)
from .selftest_a import run_selftest_part_a
from .selftest_b import run_selftest_part_b
from .selftest_c import run_selftest_part_c
