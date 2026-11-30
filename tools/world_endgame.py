"""Read completed EW4 observations and evaluate all 9 Gameplay Dimensions.

Backward-compatible single-run API & CLI:
  endgame_report(folder, window=50)
  experience_metrics(folder, seat=None)
  python tools/world_endgame.py <observation_dir> [--window 50] [--metrics] [--seat N]

Multi-run V3.4 Gameplay Dimension aggregators & CLI:
  compute_skill_trace(tier_runs, seat=None)                       # Dim 1 (Ludii Skill Trace)
  compute_agency_metrics(counterfactual_tsv)                      # Dim 5 (Sid Meier Opportunity Cost + Pareto)
  compute_blunder_recovery_metrics(clean, local, enhanced, seat)  # Dim 6 (Gomme & Bartle R_rec)
  compute_replayability_metrics(seed_case_dirs, seat=None)        # Dim 7 (van Lent & Riedl Replayability)
  python tools/world_endgame.py --batch-metrics <spec.json>
  python tools/world_endgame.py --self-test

Pure Python 3.11 standard library (zero external dependencies).
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import sys
from typing import Optional, Sequence

_TOOLS_DIR = str(Path(__file__).resolve().parent)
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from endgame_core import (  # noqa: E402
    ADVERSE_CONTEXT_TOKENS,
    COMMAND_KIND_NORMALIZE,
    DEFAULT_R7_PRUSSIA_STALEMATE,
    DEFAULT_R7_SEEDS_ROOT,
    DEFAULT_V2_PRUSSIA_LONGGAME,
    EXPOSED_CONTEXT_TOKENS,
    FORTIFIED_CONTEXT_TOKENS,
    HIGH_LEVERAGE_CONTEXT_TOKENS,
    HIGH_LEVERAGE_KINDS,
    LEGACY_COARSE_KINDS,
    LEGACY_COARSE_KIND_SET,
    TACTICAL_CLASSES,
    TACTICAL_CLASS_SET,
    _COUNTRY_TAG_SEATS,
    _authoritative_folder_witnesses,
    _average_ranks,
    _compute_narrative_metrics,
    _count_sign_flips,
    _extract_campaign_record,
    _first_present,
    _first_present_str,
    _folder_campaign_identity,
    _infer_folder_seed_and_seat,
    _make_synthetic_case,
    _norm_pairwise_diff,
    _normalize_declared_seeds,
    _pareto_dominates,
    _parse_flag_tokens,
    _parse_id_set,
    _percentile,
    _power_index,
    _recover_seed_from_initial_save,
    _register_facade_module,
    _resolve_batch_path,
    _safe_float,
    _safe_int,
    _same_campaign_observation,
    _same_tsv_records,
    _tsv_is_same_or_prefix,
    _unmix64_splitmix,
    _verified_endgame_player_won,
    _write_tsv,
    compute_agency_metrics,
    compute_blunder_recovery_metrics,
    compute_observatory_diff,
    compute_replayability_metrics,
    compute_skill_trace,
    endgame_report,
    exact_sign_test_p,
    experience_metrics,
    jaccard_distance,
    jensen_shannon_divergence,
    normalized_levenshtein_distance,
    normalized_shannon_entropy,
    ols_slope,
    pearson_r,
    records,
    run_batch_metrics,
    run_self_test,
    shannon_entropy_bits,
    spearman_rho,
    wilcoxon_signed_rank_p,
)

if __name__ in sys.modules:
    _register_facade_module(sys.modules[__name__])


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("observation", nargs="?", type=Path, help="Single observation directory")
    parser.add_argument("--window", default=50, type=int, help="Endgame trailing window in rounds")
    parser.add_argument("--metrics", action="store_true", help="Output 9-dimension experience_metrics JSON")
    parser.add_argument("--seat", default=None, type=int, help="Override focal seat for --metrics or batch modes")
    parser.add_argument("--batch-metrics", "--cohort-manifest", type=Path, default=None, help="JSON spec file for multi-run batch aggregators")
    parser.add_argument("--replayability", nargs="+", type=Path, default=None, help="Compute Dim 7 replayability across seed dirs")
    parser.add_argument("--agency", type=Path, default=None, help="Compute Dim 5 agency metrics from counterfactual TSV")
    parser.add_argument("--blunder-recovery", nargs=3, type=Path, metavar=("CLEAN", "LOCAL", "ENHANCED"), default=None,
                        help="Compute Dim 6 blunder recovery elasticity from (clean, blunder_local, blunder_enhanced) dirs")
    parser.add_argument("--observatory-diff", nargs="+", type=Path, default=None,
                        help="Baseline run directories for non-blocking multi-seed telemetry distribution comparison")
    parser.add_argument("--observatory-schema", choices=("v1", "v2"), default="v1")
    parser.add_argument("--format", choices=("json", "markdown"), default="json")
    parser.add_argument("--candidate-dirs", nargs="+", type=Path, default=None,
                        help="Candidate run directories paired with --observatory-diff")
    parser.add_argument("--self-test", action="store_true", help="Run synthetic + real-log self-test suite")
    parser.add_argument("--operator-smoke", action="store_true", help="Read Stage 0b and V3.5 operator probes")
    args = parser.parse_args(argv)
    if args.operator_smoke:
        if args.observation is None:
            parser.error("--operator-smoke requires an observation directory")
        from endgame_core.operator_smoke import operator_smoke
        print(json.dumps(operator_smoke(args.observation, args.seat), indent=2))
        return 0

    if args.self_test:
        result = run_self_test()
        if result == 0:
            from endgame_core.observatory_v2_selftest import run_v2_tests
            run_v2_tests()
        return result

    if args.observatory_schema == "v2":
        from endgame_core.observatory_v2 import cli
        try:
            output = cli(args, parser)
        except (ValueError, OSError) as error:
            parser.error(str(error))
        if hasattr(sys.stdout, "reconfigure"):
            sys.stdout.reconfigure(encoding="utf-8")
        sys.stdout.write(output)
        return 0

    if args.observatory_diff is not None:
        if not args.candidate_dirs:
            parser.error("--observatory-diff requires --candidate-dirs")
        print(json.dumps(compute_observatory_diff(args.observatory_diff, args.candidate_dirs, seat=args.seat), indent=2))
        return 0

    if args.batch_metrics is not None:
        spec = json.loads(args.batch_metrics.read_text(encoding="utf-8-sig"))
        print(json.dumps(run_batch_metrics(spec, cli_seat=args.seat, base_dir=args.batch_metrics.parent), indent=2))
        return 0

    if args.replayability is not None:
        print(json.dumps(compute_replayability_metrics(args.replayability, seat=args.seat), indent=2))
        return 0

    if args.agency is not None:
        print(json.dumps(compute_agency_metrics(args.agency), indent=2))
        return 0

    if args.blunder_recovery is not None:
        clean_d, loc_d, enh_d = args.blunder_recovery
        print(json.dumps(compute_blunder_recovery_metrics(clean_d, loc_d, enh_d, seat=args.seat), indent=2))
        return 0

    if args.observation is None:
        parser.error("Provide an observation directory, --batch-metrics, --replayability, --agency, --blunder-recovery, or --self-test")

    data = experience_metrics(args.observation, seat=args.seat) if args.metrics else endgame_report(args.observation, args.window)
    print(json.dumps(data, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
