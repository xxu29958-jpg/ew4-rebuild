"""Modularized core package for tools/world_endgame.py."""
from __future__ import annotations

from .combat_and_endgame import (
    _extract_campaign_record,
    _verified_endgame_player_won,
    endgame_report,
)
from .cohorts_agency_batch import (
    _first_present,
    _first_present_str,
    _norm_pairwise_diff,
    _pareto_dominates,
    compute_agency_metrics,
    compute_blunder_recovery_metrics,
    run_batch_metrics,
)
from .cohorts_skill_replay import (
    compute_replayability_metrics,
    compute_skill_trace,
)
from .experience import (
    _compute_narrative_metrics,
    experience_metrics,
)
from .io_and_identity import (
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
    _count_sign_flips,
    _folder_campaign_identity,
    _infer_folder_seed_and_seat,
    _normalize_declared_seeds,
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
    _we_round,
    exact_sign_test_p,
    jaccard_distance,
    jensen_shannon_divergence,
    normalized_levenshtein_distance,
    normalized_shannon_entropy,
    ols_slope,
    pearson_r,
    records,
    shannon_entropy_bits,
    spearman_rho,
    wilcoxon_signed_rank_p,
)
from .observatory_and_synth import (
    _make_synthetic_case,
    _write_tsv,
    compute_observatory_diff,
)
from .selftest_b import run_self_test
