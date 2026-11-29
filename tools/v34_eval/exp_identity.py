"""Experience payload reconciliation and cross-snapshot campaign identity comparison."""
from __future__ import annotations

from collections import Counter
import csv
import inspect
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

from .common import (
    _attach_ledger_flags, _case_int, _read_json_checked, _resolve_json_member_path,
    _exp_values_equal, _sanitize_str, _strict_float, _strict_int, _tsv_rows_fallback, _unrounded_we,
)


def _coverage_args(we, proof):
    return {"_ledger_coverage": proof} if "_ledger_coverage" in inspect.signature(we.experience_metrics).parameters else {}


def _ledger_complete_on_disk(folder: Path, we=None, seat=None) -> Dict[str, bool]:
    """Use the paired producer's coverage, with a reader for earlier standalone producers."""
    proof: Dict[str, bool] = {}
    if we is not None and (options := _coverage_args(we, proof)):
        we.experience_metrics(folder, seat=seat, **options)
        return proof
    def closed_rows(name):
        path = folder / name
        try:
            with path.open("rb") as fh:
                fh.seek(-1, 2)
                if fh.read(1) in (b"\n", b"\r"):
                    return True, _tsv_rows_fallback(path)
        except OSError:
            pass
        return False, []

    (_, t_rows), (_, r_rows), (_, tm_rows), (ci_nl, ci_rows) = map(
        closed_rows, ("timing.tsv", "rounds.tsv", "theater-metrics.tsv", "cities.tsv"))
    (_, mr_rows), (_, hn_rows), (_, dp_rows), (_, ln_rows) = map(
        closed_rows, ("merit-ledger.tsv", "honors.tsv", "diplomacy-events.tsv", "unit-lineage.tsv"))

    max_t = max((_case_int(x.get("round")) or 0 for x in t_rows), default=0)
    r_rnds = sorted({_case_int(x.get("round")) for x in r_rows if _case_int(x.get("round")) is not None})
    r_sc = Counter(_case_int(x.get("seat")) for x in r_rows if _case_int(x.get("seat")) is not None)
    rl_s = {_case_int(x.get("seat")) for x in r_rows if r_rnds and _case_int(x.get("round")) == r_rnds[-1]}
    r_snap_ok = bool(r_rnds) and bool(r_sc) and len(set(r_sc.values())) == 1 and min(r_sc.values()) >= 2 and len(rl_s) == len(r_sc)
    max_r_played = r_rnds[-2] if len(r_rnds) >= 2 else (r_rnds[0] if r_rnds else 0)

    # The row reader discards a torn physical line. Its presence does not move any cursor.
    cm_p = folder / "commands.tsv"
    cmd_rows = _tsv_rows_fallback(cm_p) if cm_p.is_file() else []
    max_cm = max((_case_int(row.get("round")) or 0 for row in cmd_rows), default=0)
    last_step = _case_int(cmd_rows[-1].get("step")) if cmd_rows else None
    turns = folder / "country-turns.tsv"
    before_focal_end = last_step is not None and seat is not None and turns.is_file() and any(
        _case_int(row.get("country")) == seat and (_case_int(row.get("next_step")) or 0) > last_step
        for row in _tsv_rows_fallback(turns)
    )

    disk_max = max(max_t, max_r_played, max_cm)
    em_globs = getattr(getattr(we, "experience_metrics", None), "__globals__", None) if we is not None else None
    snap_fn = em_globs.get("_has_complete_terminal_country_snapshot") if isinstance(em_globs, dict) else None
    r_ok = bool(snap_fn(folder)) if callable(snap_fn) else (r_snap_ok and (r_rnds[-1] >= disk_max))
    t_ok = bool(t_rows) and (max_t >= disk_max)
    cm_ok = bool(cmd_rows) and max_cm >= disk_max

    tm_ok = False
    tm_tot_hn = 0
    if tm_rows:
        tm_rnds = sorted({_case_int(x.get("round")) for x in tm_rows if _case_int(x.get("round")) is not None})
        if tm_rnds:
            tm1 = {_case_int(x.get("seat")) for x in tm_rows if _case_int(x.get("round")) == tm_rnds[0]}
            tml = {_case_int(x.get("seat")) for x in tm_rows if _case_int(x.get("round")) == tm_rnds[-1]}
            tm_snap_req = r_rnds[-1] if r_ok else disk_max
            tm_ok = len(tml) >= len(tm1) and tm_rnds[-1] >= tm_snap_req
        tm_seats = {_case_int(x.get("seat")) for x in tm_rows if _case_int(x.get("seat")) is not None}
        tm_tot_hn = sum(
            max((_case_int(x.get("honors_count")) or 0 for x in tm_rows if _case_int(x.get("seat")) == s), default=0)
            for s in tm_seats
        )

    if ci_nl and r_ok:
        sl = sum(_case_int(x.get("city_losses")) or 0 for x in r_rows)
        mlr = max((_case_int(x.get("round")) or 0 for x in r_rows if (_case_int(x.get("city_losses")) or 0) > 0), default=0)
        mcir = max((_case_int(x.get("round")) or 0 for x in ci_rows), default=0)
        ci_ok = len(ci_rows) >= sl and (sl == 0 or mcir >= mlr - 1)
    else:
        ci_ok = ci_nl and disk_max == 0

    max_mr = max((_case_int(x.get("round")) or 0 for x in mr_rows), default=0)
    max_dp = max((_case_int(x.get("round")) or 0 for x in dp_rows), default=0)
    r_unit_seats = {
        _case_int(x.get("seat"))
        for x in r_rows
        if _case_int(x.get("seat")) is not None and ((_case_int(x.get("units")) or 0) > 0 or (_case_int(x.get("units_created")) or 0) > 0)
    }
    ln_seats = {_case_int(x.get("country")) for x in ln_rows if _case_int(x.get("country")) is not None}

    return {
        "timing": t_ok,
        "rounds": r_ok,
        "commands": cm_ok,
        "before_focal_end": before_focal_end,
        "tm": tm_ok,
        "cities": ci_ok,
        "merit": bool(mr_rows) and (tm_ok if disk_max > 0 else True) and max_mr >= disk_max,
        "honors": bool(hn_rows) and (tm_ok and len(hn_rows) >= tm_tot_hn if disk_max > 0 else True),
        "dip": bool(dp_rows) and (tm_ok if disk_max > 0 else True) and max_dp >= disk_max,
        "lineage": bool(ln_rows) and disk_max == 0 and (not r_ok or r_unit_seats.issubset(ln_seats)),
    }


_EXP_META_OR_TIMING_KEYS = frozenset({
    "observation_dir", "precision_mode", "delegation_source", "narrative_telemetry_present",
    "planning_p95_us_median", "planning_p95_us_max", "settle_p95_us_median", "round_elapsed_ms_median", "round_elapsed_ms_p95",
})

_EXP_SHARED_LEDGER_FILES = (
    "commands.tsv", "final.ew4save", "rounds.tsv", "theater-metrics.tsv", "cities.tsv", "merit-ledger.tsv", "unit-lineage.tsv",
)

_EXP_NARRATIVE_METRIC_KEYS = (
    "commander_career_arcs", "force_preserved_events", "causal_arc_continuity", "diplomatic_consequence_rate", "veteran_regiment_lineages",
)

_EXP_CMD_DEPENDENT_KEYS = frozenset({
    "tactical_schema", "tactical_entropy", "dead_tactic_rate", "tactical_class_counts", "tactical_appropriateness",
    "seat_tactical_entropy", "seat_dead_tactic_rate", "first_seat_contact_round", "first_effective_contact_round",
    "idle_non_prep_rounds", "idle_non_prep_ratio", "all_belligerent_idle_ratio", "human_apt_median", "human_apt_p95", "high_leverage_decision_ratio",
})


def _reconcile_experience_metrics_obj(
    obj: Dict[str, Any],
    label: str,
    we,
    default_seat: Optional[int] = None,
    json_path: Optional[Path] = None,
    research_root: Optional[Path] = None,
) -> Tuple[Optional[Dict[str, Any]], Optional[str]]:
    if not ("delegation_source" in obj and "played_rounds" in obj):
        return obj, None
    if default_seat is not None and default_seat < 0:
        return None, f"{label}: invalid seat override {default_seat}"
    if "seat" in obj and obj["seat"] is not None:
        em_seat = _strict_int(obj["seat"])
        if em_seat is None or em_seat < 0:
            return None, f"{label}: invalid seat in experience_metrics"
        if default_seat is not None and em_seat != default_seat:
            return None, f"{label}: requested seat {default_seat} conflicts with experience_metrics seat {em_seat}"
    else:
        em_seat = default_seat
    is_unr_em = obj.get("precision_mode") == "float64_unrounded"
    obs_dir = obj.get("observation_dir")
    resolved_obs_p: Optional[Path] = (
        _resolve_json_member_path(obs_dir, json_path, research_root)
        if isinstance(obs_dir, str) and obs_dir.strip()
        else None
    )
    if we is not None and resolved_obs_p is not None and resolved_obs_p.is_dir():
        obs_p = resolved_obs_p
        has_exp_em = (obs_p / "experiment.tsv").is_file()
        has_r_em = (obs_p / "rounds.tsv").is_file()
        has_t_em = (obs_p / "timing.tsv").is_file()
        has_ci_em = (obs_p / "cities.tsv").is_file()
        has_cm_em = (obs_p / "commands.tsv").is_file()
        has_tm_em = (obs_p / "theater-metrics.tsv").is_file()
        has_mr_em = (obs_p / "merit-ledger.tsv").is_file()
        has_hn_em = (obs_p / "honors.tsv").is_file()
        has_dp_em = (obs_p / "diplomacy-events.tsv").is_file()
        has_ln_em = (obs_p / "unit-lineage.tsv").is_file()
        has_all_sources = all((has_exp_em, has_r_em, has_t_em, has_ci_em, has_cm_em, has_tm_em))
        if not has_all_sources and not is_unr_em:
            return None, f"{label}: legacy rounded experience_metrics export lacks float64_unrounded precision"
        comp_disk: Dict[str, bool] = {}
        proof_args = _coverage_args(we, comp_disk)
        try:
            with _unrounded_we(we):
                recomp = _attach_ledger_flags(dict(we.experience_metrics(obs_p, seat=em_seat, **proof_args)), obs_p, comp_disk)
        except (OSError, ValueError, KeyError, TypeError) as exc:
            em_globs = getattr(we.experience_metrics, "__globals__", None)
            if "Incomplete final country snapshot" in str(exc) and isinstance(em_globs, dict) and "_verified_endgame_player_won" in em_globs:
                orig_vepw = em_globs["_verified_endgame_player_won"]
                try:
                    em_globs["_verified_endgame_player_won"] = lambda *_a, **_kw: None
                    with _unrounded_we(we):
                        recomp = _attach_ledger_flags(dict(we.experience_metrics(obs_p, seat=em_seat, **proof_args)), obs_p, comp_disk)
                    for wk in ("player_won", "eventual_winner_seat", "global_lead_changes_per_30r", "ludii_drama", "max_comeback_deficit"):
                        recomp[wk] = None
                except (OSError, ValueError, KeyError, TypeError) as exc2:
                    return None, f"{label}: {_sanitize_str(str(exc2))}"
                finally:
                    em_globs["_verified_endgame_player_won"] = orig_vepw
            else:
                return None, f"{label}: {_sanitize_str(str(exc))}"
        has_eg_em = recomp.get("player_won") is not None

        tol_em = 1e-9 if is_unr_em else 2e-4

        def _val_matches_recomp(k_chk: str) -> bool:
            if k_chk not in obj:
                return True
            v_r = recomp.get(k_chk)
            v_s = obj[k_chk]
            if v_r is None:
                return v_s is None
            if isinstance(v_r, (bool, str)):
                return v_s == v_r
            if isinstance(v_r, int):
                return _strict_int(v_s) == v_r
            if isinstance(v_r, float):
                sf = _strict_float(v_s)
                c_r = v_r if is_unr_em else round(v_r, 4)
                return sf is not None and abs(sf - c_r) <= tol_em
            if isinstance(v_r, dict):
                if not isinstance(v_s, dict) or set(v_s.keys()) != set(v_r.keys()):
                    return False
                for sk_c, sv_r in v_r.items():
                    sv_s = v_s[sk_c]
                    if sv_r is None:
                        if sv_s is not None:
                            return False
                    elif isinstance(sv_r, (bool, str)):
                        if sv_s != sv_r:
                            return False
                    elif isinstance(sv_r, int):
                        if _strict_int(sv_s) != sv_r:
                            return False
                    elif isinstance(sv_r, float):
                        ssf_c = _strict_float(sv_s)
                        sc_r = sv_r if is_unr_em else round(sv_r, 4)
                        if ssf_c is None or abs(ssf_c - sc_r) > tol_em:
                            return False
                return True
            return v_s == v_r

        def _chk_mono(m_keys: Sequence[str]) -> Optional[str]:
            for mk in m_keys:
                if isinstance(recomp.get(mk), int) and mk in obj:
                    si = _strict_int(obj.get(mk))
                    if si is None or si < int(recomp[mk]):
                        return f"{label}: experience_metrics.{mk} disagrees with observation_dir"
            return None

        def _clr(c_keys: Sequence[str]) -> None:
            for ck in c_keys:
                recomp[ck] = None

        if not proof_args:
            comp_disk = _ledger_complete_on_disk(obs_p, we, recomp.get("seat"))
        source = obj.get("delegation_source")
        missing_theater = source == "theater_metrics" and not has_tm_em
        # Pre-Wave 40 exports used commands when no focal theater row had arrived.
        legacy_command_source = (
            source == "commands_fallback" and recomp.get("delegation_source") == "theater_metrics"
            and not comp_disk["tm"] and recomp.get("opening_doctrine") is None
        )
        if missing_theater or legacy_command_source:
            recomp.update(delegation_source=source, delegation_offload_ratio=None)
        comp_disk["rounds"] &= recomp.get("swing_volatility") is not None
        comp_disk["commands"] &= recomp.get("tactical_schema") is not None
        submitted_rounds = _strict_int(obj.get("played_rounds"))
        if (has_exp_em and comp_disk["timing"] and not comp_disk["rounds"] and not comp_disk["commands"]
                and submitted_rounds is not None and submitted_rounds > (recomp.get("played_rounds") or 0)):
            exp = next(iter(_tsv_rows_fallback(obs_p / "experiment.tsv")), {})
            if "advisor_seed" in exp and submitted_rounds <= (_case_int(exp.get("observation_rounds")) or 0):
                comp_disk["timing"] = False
        prim_map = {
            "tactical": {"commands"},
            "tension": {"rounds", "timing", "cities"},
            "war_pacing": {"rounds", "timing", "cities", "commands"},
            "narrative": {"merit", "honors", "dip", "lineage", "cities", "rounds"},
        }
        if label == "cognitive":
            prim_l = {"commands", "rounds", "timing"}
            if obj.get("delegation_source") == "theater_metrics" or recomp.get("delegation_source") == "theater_metrics":
                prim_l.add("tm")
            if obj.get("tactical_schema") != "wave4" and recomp.get("tactical_schema") != "wave4":
                prim_l.add("cities")
        else:
            prim_l = prim_map.get(label, {"timing", "rounds", "commands", "tm", "cities", "merit", "honors", "dip", "lineage"})

        def _allow_prefix(lname: str) -> bool:
            return (not comp_disk[lname]) or (lname not in prim_l)

        eff_t_em, eff_r_em, eff_cm_em = has_t_em, has_r_em and bool(recomp.get("initial_cities") is not None), has_cm_em
        eff_tm_em, eff_ci_em = has_tm_em, has_ci_em
        eff_mr_em, eff_hn_em, eff_dp_em, eff_ln_em = has_mr_em, has_hn_em, has_dp_em, has_ln_em

        t_pure = ("played_rounds", "planning_p95_us_median", "planning_p95_us_max", "settle_p95_us_median", "round_elapsed_ms_median", "round_elapsed_ms_p95")
        if has_t_em and _allow_prefix("timing") and not all(_val_matches_recomp(k) for k in t_pure):
            err_t = _chk_mono(("played_rounds", "planning_p95_us_max"))
            if err_t:
                return None, err_t
            eff_t_em = False
            recomp["_has_timing_tsv"] = False
            _clr((*(t_pure[1:] if (eff_r_em and comp_disk.get("snapshot", comp_disk["rounds"])) else t_pure), "city_transfers_window", "early_mid_late_transfer_rates", "late_choke_ratio", "decisive_breakthrough_rate", "lead_changes_per_30r", "global_lead_changes_per_30r", "idle_non_prep_rounds", "idle_non_prep_ratio", "all_belligerent_idle_ratio", "human_apt_median", "human_apt_p95"))
            if not (proof_args and comp_disk.get("snapshot", comp_disk["rounds"]) and comp_disk["tm"] and not comp_disk["timing"]):
                _clr(("directive_rounds", "reserve_assignment_rounds", "support_grant_rounds"))
                if obj.get("delegation_source") == "theater_metrics" or recomp.get("delegation_source") == "theater_metrics":
                    recomp["delegation_offload_ratio"] = None

        r_pure = ("initial_cities", "final_cities", "seat_city_gains", "seat_city_losses", "seat_units_created", "seat_units_removed", "final_gold", "final_industry", "final_food", "longest_rounds_without_city_loss", "cityless_countries_count", "swing_volatility", "surge_territorial_coupling")
        if has_r_em and ((not comp_disk.get("snapshot", comp_disk["rounds"])) or ("rounds" not in prim_l)) and not all(_val_matches_recomp(k) for k in r_pure):
            if recomp.get("initial_cities") is not None and "initial_cities" in obj and _strict_int(obj.get("initial_cities")) != recomp["initial_cities"]:
                return None, f"{label}: experience_metrics.initial_cities disagrees with observation_dir"
            err_r = _chk_mono(("seat_city_gains", "seat_city_losses", "seat_units_created", "seat_units_removed"))
            if err_r:
                return None, err_r
            eff_r_em = False
            recomp["_has_rounds_tsv"] = False
            _clr((*r_pure, "player_won", "lead_changes_per_30r", "global_lead_changes_per_30r", "eventual_winner_seat", "ludii_drama", "max_comeback_deficit", "first_seat_contact_round", "first_effective_contact_round", "idle_non_prep_rounds", "idle_non_prep_ratio", "all_belligerent_idle_ratio", "diplomatic_consequence_rate"))
            apt = ("human_apt_median", "human_apt_p95")
            recomp["_has_focal_rounds"] = all(recomp.get(k) is not None and _val_matches_recomp(k) for k in apt)
            if not recomp["_has_focal_rounds"]:
                _clr(apt)
            if not has_t_em:
                _clr(("directive_rounds", "reserve_assignment_rounds", "support_grant_rounds"))
                if obj.get("delegation_source") == "theater_metrics" or recomp.get("delegation_source") == "theater_metrics":
                    recomp["delegation_offload_ratio"] = None

        workload = ("human_apt_median", "human_apt_p95", "high_leverage_decision_ratio")
        focal_only = recomp.get("tactical_schema") is None and any(recomp.get(k) is not None for k in workload)
        cm_pure = ("tactical_schema", "tactical_entropy", "dead_tactic_rate", "tactical_class_counts", "tactical_appropriateness", "seat_tactical_entropy", "seat_dead_tactic_rate")
        # A historical tactical sample can precede the last recorded human turn. Compare
        # its committed counts to the frozen superset, then publish the readable sample.
        archived_sample = (comp_disk["before_focal_end"] and comp_disk.get("archived_tactical_sample", True)
                           and recomp.get("tactical_schema") is not None
                           and recomp.get("high_leverage_decision_ratio") is None
                           and _is_strict_tactical_counts_subset(recomp.get("tactical_class_counts"), obj.get("tactical_class_counts")))
        if has_cm_em and (_allow_prefix("commands") or archived_sample) and not all(_val_matches_recomp(k) for k in cm_pure):
            if recomp.get("tactical_schema") is not None and "tactical_schema" in obj and obj.get("tactical_schema") != recomp["tactical_schema"]:
                return None, f"{label}: experience_metrics.tactical_schema disagrees with observation_dir"
            if isinstance(recomp.get("tactical_class_counts"), dict) and sum(recomp["tactical_class_counts"].values()) > 0 and "tactical_class_counts" in obj:
                sub_tcc = obj.get("tactical_class_counts")
                if not isinstance(sub_tcc, dict) or any((_strict_int(sub_tcc.get(ck)) is None or int(_strict_int(sub_tcc.get(ck))) < int(cv)) for ck, cv in recomp["tactical_class_counts"].items()):  # type: ignore[arg-type]
                    return None, f"{label}: experience_metrics.tactical_class_counts disagrees with observation_dir"
            eff_cm_em = False
            recomp["_has_commands_tsv"] = archived_sample
            if not archived_sample:
                _clr(cm_pure)
            _clr(("first_seat_contact_round", "first_effective_contact_round", "idle_non_prep_rounds", "idle_non_prep_ratio", "all_belligerent_idle_ratio"))
            if focal_only or comp_disk.get("focal_commands"):
                recomp["_has_focal_commands"] = True
            else:
                _clr(workload)
            if obj.get("delegation_source") != "theater_metrics":
                recomp["delegation_offload_ratio"] = None

        tm_play_ok = eff_t_em if has_t_em else eff_r_em
        if has_tm_em and _allow_prefix("tm"):
            tm_chk_keys = ["opening_doctrine", "honors_count", "diplomatic_event_count"]
            if tm_play_ok:
                tm_chk_keys.extend(["directive_rounds", "reserve_assignment_rounds", "support_grant_rounds"])
            if obj.get("delegation_source") == "theater_metrics" and tm_play_ok:
                tm_chk_keys.extend(["delegation_source", "delegation_offload_ratio"])
            if not all(_val_matches_recomp(tk_c) for tk_c in tm_chk_keys):
                if recomp.get("opening_doctrine") is not None and "opening_doctrine" in obj and obj.get("opening_doctrine") != recomp["opening_doctrine"]:
                    return None, f"{label}: experience_metrics.opening_doctrine disagrees with observation_dir"
                tm_mono = ("directive_rounds", "reserve_assignment_rounds", "support_grant_rounds", "honors_count", "diplomatic_event_count") if tm_play_ok else ("honors_count", "diplomatic_event_count")
                err_tm = _chk_mono(tm_mono)
                if err_tm:
                    return None, err_tm
                if recomp.get("delegation_source") == "theater_metrics" and "delegation_source" in obj and obj.get("delegation_source") != "theater_metrics":
                    return None, f"{label}: experience_metrics.delegation_source disagrees with observation_dir"
                eff_tm_em = False
                recomp["_has_tm_tsv"] = False
                _clr(("opening_doctrine", "directive_rounds", "reserve_assignment_rounds", "support_grant_rounds", "honors_count", "diplomatic_event_count"))
                if obj.get("delegation_source") == "theater_metrics" or recomp.get("delegation_source") == "theater_metrics":
                    recomp["delegation_offload_ratio"] = None

        if has_ci_em and _allow_prefix("cities"):
            ci_chk_keys = ["city_transfers_window", "early_mid_late_transfer_rates", "late_choke_ratio", "decisive_breakthrough_rate"]
            if recomp.get("scenario") is not None:
                ci_chk_keys.append("vienna_first_loss_round")
            if not all(_val_matches_recomp(ck_c) for ck_c in ci_chk_keys):
                if recomp.get("vienna_first_loss_round") is not None and "vienna_first_loss_round" in obj and _strict_int(obj.get("vienna_first_loss_round")) != recomp["vienna_first_loss_round"]:
                    return None, f"{label}: experience_metrics.vienna_first_loss_round disagrees with observation_dir"
                if eff_t_em:
                    err_ci = _chk_mono(("city_transfers_window",))
                    if err_ci:
                        return None, err_ci
                    r_eml, s_eml = recomp.get("early_mid_late_transfer_rates"), obj.get("early_mid_late_transfer_rates")
                    if isinstance(r_eml, dict) and "early_mid_late_transfer_rates" in obj:
                        if not isinstance(s_eml, dict) or any((_strict_float(s_eml.get(bk)) is None or float(_strict_float(s_eml.get(bk))) + tol_em < float(bv)) for bk, bv in r_eml.items()):  # type: ignore[arg-type]
                            return None, f"{label}: experience_metrics.early_mid_late_transfer_rates disagrees with observation_dir"
                eff_ci_em = False
                recomp["_has_cities_tsv"] = False
                _clr(("vienna_first_loss_round", "city_transfers_window", "early_mid_late_transfer_rates", "late_choke_ratio", "decisive_breakthrough_rate", "first_effective_contact_round", "diplomatic_consequence_rate"))
                if (obj.get("tactical_schema") != "wave4") and (recomp.get("tactical_schema") != "wave4"):
                    recomp["high_leverage_decision_ratio"] = None

        if has_mr_em and _allow_prefix("merit") and not all(_val_matches_recomp(k) for k in ("commander_career_arcs", "force_preserved_events")):
            err_mr = _chk_mono(("commander_career_arcs", "force_preserved_events"))
            if err_mr:
                return None, err_mr
            eff_mr_em = False
            recomp["_has_merit_tsv"] = False
            _clr(("commander_career_arcs", "force_preserved_events", "causal_arc_continuity"))
        if has_hn_em and _allow_prefix("honors") and not _val_matches_recomp("causal_arc_continuity"):
            eff_hn_em = False
            recomp["_has_honors_tsv"] = False
            recomp["causal_arc_continuity"] = None
        if has_dp_em and _allow_prefix("dip") and not _val_matches_recomp("diplomatic_consequence_rate"):
            eff_dp_em = False
            recomp["_has_dip_tsv"] = False
            recomp["diplomatic_consequence_rate"] = None
        if has_ln_em and _allow_prefix("lineage") and not _val_matches_recomp("veteran_regiment_lineages"):
            err_ln = _chk_mono(("veteran_regiment_lineages",))
            if err_ln:
                return None, err_ln
            eff_ln_em = False
            recomp["_has_lineage_tsv"] = False
            recomp["veteran_regiment_lineages"] = None

        def _field_source_available(key_name: str) -> bool:
            if key_name == "scenario":
                return recomp.get("scenario") is not None
            if key_name == "seat":
                return has_exp_em or has_tm_em or has_cm_em or (obs_p / "initial.ew4save").is_file() or (obs_p / "final.ew4save").is_file()
            if key_name in t_pure:
                return eff_t_em or (key_name == "played_rounds" and eff_r_em and recomp.get("played_rounds") is not None and obj.get("played_rounds") is not None)
            if key_name == "vienna_first_loss_round":
                return eff_ci_em and (recomp.get("scenario") is not None)
            if key_name in ("city_transfers_window", "early_mid_late_transfer_rates", "late_choke_ratio", "decisive_breakthrough_rate"):
                return eff_ci_em and eff_t_em
            if key_name in workload:
                return (eff_cm_em or focal_only) and recomp.get(key_name) is not None
            if key_name in cm_pure:
                return eff_cm_em
            if key_name in r_pure:
                return eff_r_em
            if key_name == "lead_changes_per_30r":
                return eff_r_em and eff_t_em
            if key_name == "player_won":
                return eff_r_em and comp_disk["rounds"] and (recomp.get("eventual_winner_seat") is not None) and has_eg_em and (obj.get("player_won") is not None)
            if key_name == "global_lead_changes_per_30r":
                return eff_r_em and eff_t_em and comp_disk["rounds"] and (recomp.get("eventual_winner_seat") is not None)
            if key_name in ("eventual_winner_seat", "ludii_drama", "max_comeback_deficit"):
                return eff_r_em and comp_disk["rounds"] and (recomp.get("eventual_winner_seat") is not None)
            if key_name == "first_seat_contact_round":
                return eff_r_em and eff_cm_em
            if key_name == "first_effective_contact_round":
                return eff_r_em and eff_cm_em and eff_ci_em
            if key_name in ("idle_non_prep_rounds", "idle_non_prep_ratio", "all_belligerent_idle_ratio"):
                return eff_r_em and eff_cm_em and eff_t_em and recomp.get(key_name) is not None
            if key_name in ("opening_doctrine", "honors_count", "diplomatic_event_count"):
                return eff_tm_em
            if key_name in ("directive_rounds", "reserve_assignment_rounds", "support_grant_rounds"):
                return eff_tm_em and tm_play_ok
            if key_name in ("delegation_source", "delegation_offload_ratio"):
                if obj.get("delegation_source") == "theater_metrics":
                    return eff_tm_em and tm_play_ok
                if key_name == "delegation_offload_ratio" and recomp.get(key_name) is None:
                    return False
                return (eff_tm_em and tm_play_ok and recomp.get("delegation_source") == "theater_metrics") or eff_cm_em
            if key_name == "narrative_telemetry_present":
                return (eff_mr_em and eff_hn_em and eff_dp_em and eff_ln_em) or (
                    bool(recomp.get("narrative_telemetry_present")) == bool(obj.get("narrative_telemetry_present"))
                )
            if key_name in ("commander_career_arcs", "force_preserved_events"):
                return eff_mr_em
            if key_name == "causal_arc_continuity":
                return eff_mr_em and eff_hn_em
            if key_name == "diplomatic_consequence_rate":
                return eff_dp_em and eff_ci_em and eff_r_em
            if key_name == "veteran_regiment_lineages":
                return eff_ln_em
            return has_all_sources and eff_t_em and eff_r_em and eff_cm_em and eff_tm_em and eff_ci_em

        if (
            not has_eg_em
            and eff_r_em
            and comp_disk["rounds"]
            and recomp.get("eventual_winner_seat") is not None
            and _strict_int(obj.get("eventual_winner_seat")) == em_seat
            and recomp.get("eventual_winner_seat") != em_seat
            and (obj.get("player_won") is True or "player_won" not in obj)
        ):
            em_globs_w = getattr(we.experience_metrics, "__globals__", None)
            if isinstance(em_globs_w, dict) and "_verified_endgame_player_won" in em_globs_w:
                orig_vepw_w = em_globs_w["_verified_endgame_player_won"]
                try:
                    em_globs_w["_verified_endgame_player_won"] = lambda *_a, **_kw: True
                    with _unrounded_we(we):
                        recomp_win = dict(we.experience_metrics(obs_p, seat=em_seat))
                    for wk_keep in ("eventual_winner_seat", "ludii_drama", "max_comeback_deficit", *(("global_lead_changes_per_30r",) if eff_t_em else ())):
                        recomp[wk_keep] = recomp_win.get(wk_keep)
                finally:
                    em_globs_w["_verified_endgame_player_won"] = orig_vepw_w
        for k_em, v_reb in recomp.items():
            if k_em.startswith("_") or k_em in ("observation_dir", "precision_mode") or k_em not in obj:
                continue
            if not _field_source_available(k_em):
                continue
            v_sub = obj[k_em]
            if not isinstance(v_reb, dict):
                if not _val_matches_recomp(k_em):
                    return None, f"{label}: experience_metrics.{k_em} disagrees with observation_dir"
            else:
                if not isinstance(v_sub, dict) or set(v_sub.keys()) != set(v_reb.keys()):
                    return None, f"{label}: experience_metrics.{k_em} disagrees with observation_dir"
                for sk_em, sv_reb in v_reb.items():
                    sv_sub = v_sub[sk_em]
                    if sv_reb is None:
                        if sv_sub is not None:
                            return None, f"{label}: experience_metrics.{k_em}.{sk_em} disagrees with observation_dir"
                    elif isinstance(sv_reb, (bool, str)):
                        if sv_sub != sv_reb:
                            return None, f"{label}: experience_metrics.{k_em}.{sk_em} disagrees with observation_dir"
                    elif isinstance(sv_reb, int):
                        if _strict_int(sv_sub) != sv_reb:
                            return None, f"{label}: experience_metrics.{k_em}.{sk_em} disagrees with observation_dir"
                    elif isinstance(sv_reb, float):
                        ssf = _strict_float(sv_sub)
                        scmp = sv_reb if is_unr_em else round(sv_reb, 4)
                        if ssf is None or abs(ssf - scmp) > tol_em:
                            return None, f"{label}: experience_metrics.{k_em}.{sk_em} disagrees with observation_dir"
        return recomp, None
    if not is_unr_em:
        return None, f"{label}: legacy rounded experience_metrics export lacks float64_unrounded precision"
    if resolved_obs_p is not None and str(resolved_obs_p) != obs_dir:
        return dict(obj, observation_dir=str(resolved_obs_p)), None
    return obj, None


def _read_optional_dim_dict(
    path: Optional[Path],
    label: str,
    we=None,
    default_seat: Optional[int] = None,
    research_root: Optional[Path] = None,
) -> Tuple[Optional[Dict[str, Any]], Optional[str]]:
    found, obj, err = _read_json_checked(path)
    if not found:
        return None, None
    if err is not None or not isinstance(obj, dict):
        return None, f"{label}: {err or 'malformed JSON root'}"
    return _reconcile_experience_metrics_obj(
        obj, label, we, default_seat=default_seat, json_path=path, research_root=research_root
    )


def _build_eff_exp_payload(raw: Dict[str, Any], rec: Dict[str, Any]) -> Dict[str, Any]:
    eff = {
        k: (rec.get(k) if rec.get(k) is not None else raw.get(k))
        for k in (set(raw.keys()) | set(rec.keys()))
        if not str(k).startswith("_") and k not in _EXP_META_OR_TIMING_KEYS
    }
    nar_pres = (
        rec.get("narrative_telemetry_present")
        if rec.get("narrative_telemetry_present") is not None
        else raw.get("narrative_telemetry_present")
    )
    if nar_pres is False:
        for nk in _EXP_NARRATIVE_METRIC_KEYS:
            eff[nk] = None
    if eff.get("tactical_schema") is None:
        eff["tactical_appropriateness"] = None
    return eff


def _is_strict_tactical_counts_subset(tcc_a: Any, tcc_b: Any) -> bool:
    if not (isinstance(tcc_a, dict) and isinstance(tcc_b, dict)):
        return False
    if not tcc_a or set(tcc_a.keys()) != set(tcc_b.keys()):
        return False
    vals_a: Dict[str, int] = {}
    vals_b: Dict[str, int] = {}
    for k in tcc_a:
        ia, ib = _strict_int(tcc_a[k]), _strict_int(tcc_b[k])
        if ia is None or ib is None or ia < 0 or ib < 0:
            return False
        vals_a[k] = ia
        vals_b[k] = ib
    sum_a = sum(vals_a.values())
    sum_b = sum(vals_b.values())
    if sum_a == sum_b or min(sum_a, sum_b) <= 0:
        return False
    if sum_a < sum_b:
        return all(vals_a[k] <= vals_b[k] for k in vals_a)
    return all(vals_b[k] <= vals_a[k] for k in vals_a)


def _is_nondecreasing_int_prefix(eff_a: Dict[str, Any], eff_b: Dict[str, Any], keys: Sequence[str]) -> bool:
    pairs: List[Tuple[int, int]] = []
    for k in keys:
        va, vb = eff_a.get(k), eff_b.get(k)
        if va is not None and vb is not None:
            ia, ib = _strict_int(va), _strict_int(vb)
            if ia is None or ib is None or ia < 0 or ib < 0:
                return False
            pairs.append((ia, ib))
    if not pairs:
        return False
    a_le_b = all(ia <= ib for ia, ib in pairs) and any(ia < ib for ia, ib in pairs)
    b_le_a = all(ib <= ia for ia, ib in pairs) and any(ib < ia for ia, ib in pairs)
    return a_le_b or b_le_a


def _is_cities_prefix(eff_a: Dict[str, Any], eff_b: Dict[str, Any], tol_id: float) -> bool:
    va_v, vb_v = eff_a.get("vienna_first_loss_round"), eff_b.get("vienna_first_loss_round")
    if va_v is not None and vb_v is not None and _strict_int(va_v) != _strict_int(vb_v):
        return False
    wa = _strict_int(eff_a.get("city_transfers_window")) if eff_a.get("city_transfers_window") is not None else None
    wb = _strict_int(eff_b.get("city_transfers_window")) if eff_b.get("city_transfers_window") is not None else None
    er_a, er_b = eff_a.get("early_mid_late_transfer_rates"), eff_b.get("early_mid_late_transfer_rates")
    if isinstance(er_a, dict) and isinstance(er_b, dict):
        ep_keys = ("early_r1_10", "mid_r11_25", "late_r26_plus")
        if all(k in er_a and k in er_b for k in ep_keys):
            sa = tuple(_strict_float(er_a[k]) for k in ep_keys)
            sb = tuple(_strict_float(er_b[k]) for k in ep_keys)
            if any(x is None or x < -tol_id for x in sa + sb):
                return False

            def _dir_ok(sh: Tuple[Any, ...], fl: Tuple[Any, ...], w_sh: Optional[int], w_fl: Optional[int]) -> bool:
                if w_sh is not None and w_fl is not None and w_sh > w_fl:
                    return False
                if not (sh[0] <= fl[0] + tol_id and sh[1] <= fl[1] + tol_id and sh[2] <= fl[2] + tol_id):
                    return False
                if not (
                    sh[0] < fl[0] - tol_id
                    or sh[1] < fl[1] - tol_id
                    or sh[2] < fl[2] - tol_id
                    or (w_sh is not None and w_fl is not None and w_sh < w_fl)
                ):
                    return False
                if sh[2] > tol_id:
                    return abs(sh[0] - fl[0]) <= tol_id and abs(sh[1] - fl[1]) <= tol_id
                if sh[1] > tol_id:
                    return abs(sh[0] - fl[0]) <= tol_id
                return True

            return _dir_ok(sa, sb, wa, wb) or _dir_ok(sb, sa, wb, wa)
    if wa is not None and wb is not None and wa != wb and min(wa, wb) >= 0:
        return True
    return False


def _shared_keys_equal(eff_a: Dict[str, Any], eff_b: Dict[str, Any], keys: Sequence[str], tol_id: float) -> bool:
    for k in keys:
        va, vb = eff_a.get(k), eff_b.get(k)
        if va is not None and vb is not None and not _exp_values_equal(va, vb, tol_id):
            return False
    return True


def _compare_exp_payload_identity(
    raw_a: Dict[str, Any],
    rec_a: Dict[str, Any],
    raw_b: Dict[str, Any],
    rec_b: Dict[str, Any],
) -> str:
    eff_a = _build_eff_exp_payload(raw_a, rec_a)
    eff_b = _build_eff_exp_payload(raw_b, rec_b)

    if eff_a.get("scenario") is not None and eff_b.get("scenario") is not None and eff_a["scenario"] != eff_b["scenario"]:
        return "DISTINCT"
    if eff_a.get("seat") is not None and eff_b.get("seat") is not None and _strict_int(eff_a["seat"]) != _strict_int(eff_b["seat"]):
        return "DISTINCT"

    tol_id = (
        1e-9
        if (raw_a.get("precision_mode") == "float64_unrounded" and raw_b.get("precision_mode") == "float64_unrounded")
        else 2e-4
    )

    pure_cmd_keys = (
        "tactical_schema", "tactical_entropy", "dead_tactic_rate", "tactical_class_counts",
        "tactical_appropriateness", "seat_tactical_entropy", "seat_dead_tactic_rate",
    )
    has_cmd = (
        (eff_a.get("tactical_class_counts") is not None and eff_b.get("tactical_class_counts") is not None)
        or (eff_a.get("tactical_entropy") is not None and eff_b.get("tactical_entropy") is not None)
    )
    if not has_cmd:
        cmd_rel = "ABSENT"
    elif _shared_keys_equal(eff_a, eff_b, pure_cmd_keys, tol_id):
        cmd_rel = "EQUAL"
    elif eff_a.get("tactical_schema") == eff_b.get("tactical_schema") and _is_strict_tactical_counts_subset(
        eff_a.get("tactical_class_counts"), eff_b.get("tactical_class_counts")
    ):
        cmd_rel = "PREFIX"
    else:
        return "DISTINCT"

    pure_rnd_keys = (
        "initial_cities", "final_cities", "seat_city_gains", "seat_city_losses",
        "seat_units_created", "seat_units_removed", "final_gold", "final_industry", "final_food",
        "longest_rounds_without_city_loss", "cityless_countries_count", "swing_volatility", "surge_territorial_coupling",
    )
    rnd_cnt_keys = ("seat_city_gains", "seat_city_losses", "seat_units_created", "seat_units_removed", "longest_rounds_without_city_loss")
    focal_rnd_keys = (
        "initial_cities", "final_cities", "seat_city_gains", "seat_city_losses",
        "seat_units_created", "seat_units_removed", "final_gold", "final_industry", "final_food",
    )
    focal_rnd_cnt_keys = ("seat_city_gains", "seat_city_losses", "seat_units_created", "seat_units_removed")
    pure_cit_keys = ("vienna_first_loss_round", "city_transfers_window", "early_mid_late_transfer_rates", "late_choke_ratio", "decisive_breakthrough_rate")
    has_cit = (
        (eff_a.get("city_transfers_window") is not None and eff_b.get("city_transfers_window") is not None)
        or (eff_a.get("early_mid_late_transfer_rates") is not None and eff_b.get("early_mid_late_transfer_rates") is not None)
    )
    has_rnd = (
        all(eff_a.get(rk) is not None and eff_b.get(rk) is not None for rk in ("final_cities", "final_gold", "final_industry", "final_food"))
        or (eff_a.get("swing_volatility") is not None and eff_b.get("swing_volatility") is not None)
    )
    init_c_ok = (
        eff_a.get("initial_cities") is None
        or eff_b.get("initial_cities") is None
        or _strict_int(eff_a["initial_cities"]) == _strict_int(eff_b["initial_cities"])
    )
    has_focal_rnd = all(eff_a.get(rk) is not None and eff_b.get(rk) is not None for rk in ("final_cities", "final_gold", "final_industry", "final_food"))
    if not has_rnd:
        rnd_rel = "ABSENT"
    elif _shared_keys_equal(eff_a, eff_b, pure_rnd_keys, tol_id):
        rnd_rel = "EQUAL"
    elif init_c_ok and (
        _is_nondecreasing_int_prefix(eff_a, eff_b, rnd_cnt_keys)
        or _is_nondecreasing_int_prefix(eff_a, eff_b, focal_rnd_cnt_keys)
    ):
        rnd_rel = "PREFIX"
    elif has_focal_rnd and _shared_keys_equal(eff_a, eff_b, focal_rnd_keys, tol_id):
        rnd_rel = "PREFIX"
    elif (
        init_c_ok
        and _shared_keys_equal(eff_a, eff_b, focal_rnd_cnt_keys, tol_id)
        and cmd_rel == "EQUAL"
        and has_cit
        and _shared_keys_equal(eff_a, eff_b, pure_cit_keys, tol_id)
    ):
        rnd_rel = "PREFIX"
    else:
        return "DISTINCT"

    pr_a = _strict_int(eff_a["played_rounds"]) if eff_a.get("played_rounds") is not None else None
    pr_b = _strict_int(eff_b["played_rounds"]) if eff_b.get("played_rounds") is not None else None
    timing_both = pr_a is not None and pr_b is not None
    timing_equal = timing_both and pr_a == pr_b
    if timing_both and not timing_equal:
        sh_t, lg_t = (eff_a, eff_b) if int(pr_a) < int(pr_b) else (eff_b, eff_a)  # type: ignore[arg-type]
        ca_t, cb_t = sh_t.get("tactical_class_counts"), lg_t.get("tactical_class_counts")
        if cmd_rel == "PREFIX" and isinstance(ca_t, dict) and isinstance(cb_t, dict):
            if any(int(ca_t.get(k, 0)) > int(cb_t.get(k, 0)) for k in ca_t):
                return "DISTINCT"
        if rnd_rel == "PREFIX" and any(
            _strict_int(sh_t.get(k)) is not None and _strict_int(lg_t.get(k)) is not None and int(sh_t[k]) > int(lg_t[k])
            for k in focal_rnd_cnt_keys
        ):
            return "DISTINCT"

    def _cit_cnts(e_d: Dict[str, Any], pr_v: Optional[int]) -> Optional[Tuple[int, int, int]]:
        eml = e_d.get("early_mid_late_transfer_rates")
        if pr_v is None or pr_v <= 0 or not isinstance(eml, dict):
            return None
        vals = tuple(_strict_float(eml.get(k)) for k in ("early_r1_10", "mid_r11_25", "late_r26_plus"))
        if any(x is None for x in vals):
            return None
        return (round(float(vals[0]) * min(10, pr_v)), round(float(vals[1]) * min(15, max(0, pr_v - 10))), round(float(vals[2]) * max(0, pr_v - 25)))  # type: ignore[arg-type]

    cc_a, cc_b = _cit_cnts(eff_a, pr_a), _cit_cnts(eff_b, pr_b)
    if not has_cit:
        cit_rel = "ABSENT"
    elif (not timing_both or timing_equal) and _shared_keys_equal(eff_a, eff_b, pure_cit_keys, tol_id):
        cit_rel = "EQUAL"
    elif (
        timing_both and not timing_equal and cc_a is not None and cc_b is not None
        and min(int(pr_a), int(pr_b)) >= 1 and cc_a == cc_b and sum(cc_a) > 0  # type: ignore[arg-type]
        and _shared_keys_equal(eff_a, eff_b, ("vienna_first_loss_round", "decisive_breakthrough_rate"), tol_id)
    ):
        cit_rel = "EQUAL"
    elif (
        (cmd_rel == "EQUAL" and rnd_rel == "EQUAL")
        or (timing_both and not timing_equal and (cmd_rel == "EQUAL" or rnd_rel == "EQUAL"))
        or _is_cities_prefix(eff_a, eff_b, tol_id)
        or (
            cc_a is not None and cc_b is not None
            and (
                (all(x <= y for x, y in zip(cc_a, cc_b)) and (cc_a[2] == 0 or (cc_a[0] == cc_b[0] and cc_a[1] == cc_b[1])) and (cc_a[1] == 0 or cc_a[0] == cc_b[0]))
                or (all(y <= x for x, y in zip(cc_a, cc_b)) and (cc_b[2] == 0 or (cc_b[0] == cc_a[0] and cc_b[1] == cc_a[1])) and (cc_b[1] == 0 or cc_b[0] == cc_a[0]))
            )
        )
    ):
        cit_rel = "PREFIX"
    else:
        return "DISTINCT"

    if eff_a.get("opening_doctrine") is not None and eff_b.get("opening_doctrine") is not None:
        if eff_a["opening_doctrine"] != eff_b["opening_doctrine"]:
            return "DISTINCT"
    same_pr_avail = (eff_a.get("played_rounds") is None) == (eff_b.get("played_rounds") is None) and (not timing_both or timing_equal)
    tm_int_keys: List[str] = ["honors_count", "diplomatic_event_count"]
    if same_pr_avail:
        tm_int_keys.extend(["directive_rounds", "reserve_assignment_rounds", "support_grant_rounds"])
    has_tm = same_pr_avail and all(
        eff_a.get(tk) is not None and eff_b.get(tk) is not None
        for tk in ("opening_doctrine", "directive_rounds", "reserve_assignment_rounds")
    )
    if _shared_keys_equal(eff_a, eff_b, tm_int_keys, tol_id):
        tm_rel = "EQUAL" if has_tm else "ABSENT"
    elif _is_nondecreasing_int_prefix(eff_a, eff_b, tm_int_keys):
        tm_rel = "PREFIX"
    else:
        return "DISTINCT"

    nar_cnt_keys = ("commander_career_arcs", "force_preserved_events", "veteran_regiment_lineages")
    nar_all_keys: List[str] = list(nar_cnt_keys) + ["causal_arc_continuity"]
    if cit_rel in ("EQUAL", "ABSENT") and rnd_rel in ("EQUAL", "ABSENT"):
        nar_all_keys.append("diplomatic_consequence_rate")
    has_nar = (
        (isinstance(eff_a.get("veteran_regiment_lineages"), (int, float)) and isinstance(eff_b.get("veteran_regiment_lineages"), (int, float)) and eff_a["veteran_regiment_lineages"] > 0 and eff_b["veteran_regiment_lineages"] > 0)
        or (isinstance(eff_a.get("commander_career_arcs"), (int, float)) and isinstance(eff_b.get("commander_career_arcs"), (int, float)) and eff_a["commander_career_arcs"] > 0 and eff_b["commander_career_arcs"] > 0)
        or (isinstance(eff_a.get("force_preserved_events"), (int, float)) and isinstance(eff_b.get("force_preserved_events"), (int, float)) and eff_a["force_preserved_events"] > 0 and eff_b["force_preserved_events"] > 0)
        or (eff_a.get("diplomatic_consequence_rate") is not None and eff_b.get("diplomatic_consequence_rate") is not None and cit_rel != "PREFIX" and rnd_rel != "PREFIX")
    )
    if _shared_keys_equal(eff_a, eff_b, nar_all_keys, tol_id):
        nar_rel = "EQUAL" if has_nar else "ABSENT"
    elif _shared_keys_equal(eff_a, eff_b, nar_cnt_keys, tol_id) or _is_nondecreasing_int_prefix(eff_a, eff_b, nar_cnt_keys):
        nar_rel = "PREFIX"
    else:
        return "DISTINCT"

    joint_keys: List[str] = []
    if rnd_rel == "EQUAL" and same_pr_avail:
        joint_keys.extend(["lead_changes_per_30r", "global_lead_changes_per_30r"])
    ew_a, ew_b = eff_a.get("eventual_winner_seat"), eff_b.get("eventual_winner_seat")
    both_complete_eg = timing_equal and cit_rel == "EQUAL" and cmd_rel == "EQUAL" and rnd_rel == "EQUAL"
    if both_complete_eg:
        joint_keys.extend(["eventual_winner_seat", "ludii_drama", "max_comeback_deficit"])
    elif rnd_rel == "EQUAL" and ew_a is not None and ew_b is not None and ew_a == ew_b:
        joint_keys.extend(["ludii_drama", "max_comeback_deficit"])
    if cmd_rel == "EQUAL" and rnd_rel == "EQUAL":
        joint_keys.append("first_seat_contact_round")
        if cit_rel == "EQUAL":
            joint_keys.append("first_effective_contact_round")
        if timing_equal:
            joint_keys.extend(["idle_non_prep_rounds", "idle_non_prep_ratio", "all_belligerent_idle_ratio", "human_apt_median", "human_apt_p95"])
    eff_schema = eff_a.get("tactical_schema") or eff_b.get("tactical_schema")
    if cmd_rel == "EQUAL" and (eff_schema == "wave4" or cit_rel == "EQUAL"):
        joint_keys.append("high_leverage_decision_ratio")
    del_src_a = rec_a.get("delegation_source") or raw_a.get("delegation_source")
    del_src_b = rec_b.get("delegation_source") or raw_b.get("delegation_source")
    if del_src_a is not None and del_src_a == del_src_b:
        if del_src_a == "commands_fallback" and cmd_rel == "EQUAL":
            joint_keys.append("delegation_offload_ratio")
        elif del_src_a == "theater_metrics" and tm_rel == "EQUAL" and same_pr_avail:
            joint_keys.append("delegation_offload_ratio")
    if not _shared_keys_equal(eff_a, eff_b, joint_keys, tol_id):
        return "DISTINCT"

    rels = (cmd_rel, rnd_rel, cit_rel, tm_rel, nar_rel)
    if "EQUAL" in rels:
        return "DUPLICATE"
    if "PREFIX" in rels:
        def _pmax(rw: Dict[str, Any], rc: Dict[str, Any], pr_v: Optional[int]) -> Optional[int]:
            v = rc.get("planning_p95_us_max") if rc.get("planning_p95_us_max") is not None else rw.get("planning_p95_us_max")
            return _strict_int(v) if pr_v is not None and v is not None else None

        pm_a, pm_b = _pmax(raw_a, rec_a, pr_a), _pmax(raw_b, rec_b, pr_b)
        mono_keys = (*focal_rnd_cnt_keys, "honors_count", "diplomatic_event_count", "directive_rounds", "reserve_assignment_rounds", "support_grant_rounds", *nar_cnt_keys)

        def _dir_ok(s_e: Dict[str, Any], l_e: Dict[str, Any], s_c: Optional[Tuple[int, int, int]], l_c: Optional[Tuple[int, int, int]], s_pm: Optional[int], l_pm: Optional[int]) -> bool:
            ca_d, cb_d = s_e.get("tactical_class_counts"), l_e.get("tactical_class_counts")
            if cmd_rel == "PREFIX" and isinstance(ca_d, dict) and isinstance(cb_d, dict) and any(int(ca_d.get(k, 0)) > int(cb_d.get(k, 0)) for k in ca_d):
                return False
            if s_pm is not None and l_pm is not None and s_pm > l_pm:
                return False
            if any(_strict_int(s_e.get(k)) is not None and _strict_int(l_e.get(k)) is not None and int(s_e[k]) > int(l_e[k]) for k in mono_keys):
                return False
            return s_c is None or l_c is None or (all(x <= y for x, y in zip(s_c, l_c)) and (s_c[2] == 0 or (s_c[0] == l_c[0] and s_c[1] == l_c[1])) and (s_c[1] == 0 or s_c[0] == l_c[0]))

        if _shared_keys_equal(eff_a, eff_b, ("first_seat_contact_round", "first_effective_contact_round"), tol_id):
            if timing_both and not timing_equal and rels.count("PREFIX") >= 2:
                if _dir_ok(*((eff_a, eff_b, cc_a, cc_b, pm_a, pm_b) if int(pr_a) < int(pr_b) else (eff_b, eff_a, cc_b, cc_a, pm_b, pm_a))):  # type: ignore[arg-type]
                    return "AMBIGUOUS"
            elif not timing_both and (
                (cmd_rel == rnd_rel == "PREFIX" and (pr_a is None) != (pr_b is None))
                or (sum(1 for r in rels if r != "ABSENT") >= 4 and rels.count("PREFIX") >= 3)
            ):
                if _dir_ok(eff_a, eff_b, cc_a, cc_b, pm_a, pm_b) or _dir_ok(eff_b, eff_a, cc_b, cc_a, pm_b, pm_a):
                    # Terminal theater counters can identify a copy even when its timing denominator is missing.
                    same_doctrine = eff_a.get("opening_doctrine") and eff_a["opening_doctrine"] == eff_b.get("opening_doctrine")
                    if cmd_rel == rnd_rel == "PREFIX" and tm_rel == "ABSENT" and same_doctrine:
                        census = ("honors_count", "diplomatic_event_count")
                        if all(0 < (_strict_int(eff_a.get(k)) or 0) == _strict_int(eff_b.get(k)) for k in census):
                            return "DUPLICATE"
                    return "AMBIGUOUS"
        return "DISTINCT"
    return "AMBIGUOUS"
