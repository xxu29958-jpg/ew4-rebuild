"""Dimension 6 evaluator: Counterplay (alpha-Rank + Hodge NTI) and Mistake Recovery (R_rec)."""
from __future__ import annotations

import math
import os
from pathlib import Path
import re
import statistics
from typing import Any, Dict, List, Optional, Tuple

from .common import (
    _case_int,
    _first_existing,
    _folder_campaign_identity_eval,
    _gate,
    _num_gate,
    _parse_declared_seeds_eval,
    _parse_metric_num,
    _read_json,
    _read_json_checked,
    _resolve_json_member_path,
    _rollup_status,
    _round_display_floats,
    _safe_str_val,
    _sanitize_json_value,
    _sanitize_str,
    _strict_float,
    _strict_int,
)
from .dim5_and_recovery_helpers import _compute_blunder_recovery_round_aligned


def eval_dim6_counterplay_and_recovery(
    we,
    alpha_rank_path: Optional[Path],
    metagame_9p_path: Optional[Path],
    blunder_path: Optional[Path],
    gates_cfg: Dict[str, Any],
    seat: Optional[int],
    research_root: Optional[Path] = None,
) -> Dict[str, Any]:
    dim_name = "Dim 6: Counterplay (alpha-Rank) & Mistake Recovery"
    ar_found, ar_raw, ar_read_err = _read_json_checked(alpha_rank_path)
    ar_data: Optional[Dict[str, Any]] = None
    ar_file_err: Optional[str] = None
    if ar_found:
        if ar_read_err is not None or not isinstance(ar_raw, dict):
            ar_file_err = ar_read_err or "malformed alpha-Rank JSON root"
        else:
            ar_data = ar_raw

    meta9_data = _read_json(metagame_9p_path)
    br_data: Optional[Dict[str, Any]] = None
    br_file_err: Optional[str] = None
    r_rec_raw: Optional[float] = None
    r_rec_st = "MISSING"

    if blunder_path is not None and blunder_path.is_dir():
        cand_br = _first_existing(blunder_path, ["manifest.json", "blunder_manifest.json", "blunder_recovery.json"])
        if cand_br is not None:
            blunder_path = cand_br

    if blunder_path is not None and blunder_path.is_file():
        br_found, raw_br, br_err = _read_json_checked(blunder_path)
        if br_found:
            if br_err is not None or not isinstance(raw_br, dict):
                br_file_err = br_err or "malformed blunder recovery JSON root"
            else:
                unwrapped_br_envelope = False
                has_outer_br_seat = "seat" in raw_br and raw_br["seat"] is not None
                outer_br_seat_raw = raw_br.get("seat")
                has_outer_br_seeds = "seeds" in raw_br and raw_br["seeds"] is not None
                outer_br_seeds_raw = raw_br.get("seeds")
                if (
                    "blunder_recovery" in raw_br
                    and "mean_recovery_elasticity" not in raw_br
                    and "recovery_elasticity" not in raw_br
                    and "triplets" not in raw_br
                ):
                    if not isinstance(raw_br["blunder_recovery"], dict):
                        br_file_err = "malformed blunder_recovery envelope"
                    else:
                        raw_br = raw_br["blunder_recovery"]
                        unwrapped_br_envelope = True
                manifest_default_seat: Optional[int] = None
                decl_br_seeds: Optional[List[str]] = None
                if seat is not None and seat < 0:
                    br_file_err = "invalid CLI --seat override"
                if br_file_err is None:
                    if "seat" in raw_br and raw_br["seat"] is not None:
                        s_br_v = _strict_int(raw_br["seat"])
                        if s_br_v is None or s_br_v < 0:
                            br_file_err = "invalid batch seat in blunder_recovery"
                        elif has_outer_br_seat and _strict_int(outer_br_seat_raw) != s_br_v:
                            br_file_err = "outer seat conflicts with inner blunder_recovery seat"
                        else:
                            manifest_default_seat = s_br_v
                    elif has_outer_br_seat:
                        s_br_v = _strict_int(outer_br_seat_raw)
                        if s_br_v is None or s_br_v < 0:
                            br_file_err = "invalid outer seat in blunder_recovery"
                        else:
                            manifest_default_seat = s_br_v
                if br_file_err is None:
                    if "seeds" in raw_br and raw_br["seeds"] is not None:
                        decl_br_seeds, br_file_err = _parse_declared_seeds_eval(raw_br["seeds"])
                    elif "declared_seeds" in raw_br and raw_br["declared_seeds"] is not None:
                        decl_br_seeds, br_file_err = _parse_declared_seeds_eval(raw_br["declared_seeds"])
                    elif ("seeds" in raw_br and raw_br["seeds"] is None) or ("declared_seeds" in raw_br and raw_br["declared_seeds"] is None):
                        br_file_err = "null seeds list in blunder_recovery"
                    elif has_outer_br_seeds:
                        decl_br_seeds, br_file_err = _parse_declared_seeds_eval(outer_br_seeds_raw)
                if br_file_err is None:
                    if (
                        "triplets" in raw_br
                        and "mean_recovery_elasticity" not in raw_br
                        and "recovery_elasticity" not in raw_br
                        and "cases" not in raw_br
                    ):
                        if isinstance(raw_br["triplets"], list) and raw_br["triplets"] and all(isinstance(t, dict) for t in raw_br["triplets"]):
                            try:
                                seen_t_folders: set[str] = set()
                                raw_pairs: List[Tuple[Optional[float], Dict[str, Any]]] = []
                                for t in raw_br["triplets"]:
                                    if "seat" in t and t["seat"] is not None:
                                        rs_v = _strict_int(t["seat"])
                                        if rs_v is None or rs_v < 0:
                                            raise ValueError("invalid row seat in blunder_recovery triplet")
                                        row_decl_seat: Optional[int] = rs_v
                                    else:
                                        row_decl_seat = manifest_default_seat
                                    if seat is not None and row_decl_seat is not None and row_decl_seat != seat:
                                        raise ValueError(f"CLI --seat {seat} conflicts with triplet seat {row_decl_seat}")
                                    row_seat: Optional[int] = seat if seat is not None else row_decl_seat
                                    res_t_dirs: Dict[str, Any] = {}
                                    for dk in ("clean_dir", "blunder_local_dir", "blunder_enhanced_dir"):
                                        dv = t.get(dk)
                                        if isinstance(dv, str) and dv.strip():
                                            rdv = _resolve_json_member_path(dv, blunder_path, research_root)
                                            ndv = os.path.normcase(os.path.abspath(str(rdv)))
                                            if ndv in seen_t_folders:
                                                raise ValueError("duplicate campaign folder in blunder_recovery triplets")
                                            seen_t_folders.add(ndv)
                                            res_t_dirs[dk] = str(rdv)
                                        elif isinstance(dv, dict) and isinstance(dv.get("folder"), str) and dv["folder"].strip():
                                            rdv = _resolve_json_member_path(dv["folder"], blunder_path, research_root)
                                            ndv = os.path.normcase(os.path.abspath(str(rdv)))
                                            if ndv in seen_t_folders:
                                                raise ValueError("duplicate campaign folder in blunder_recovery triplets")
                                            seen_t_folders.add(ndv)
                                            res_t_dirs[dk] = {**dv, "folder": str(rdv)}
                                        else:
                                            res_t_dirs[dk] = dv
                                    raw_pairs.append(
                                        _compute_blunder_recovery_round_aligned(
                                            we,
                                            res_t_dirs["clean_dir"],
                                            res_t_dirs["blunder_local_dir"],
                                            res_t_dirs["blunder_enhanced_dir"],
                                            seat=row_seat,
                                            expected_seed=t.get("seed"),
                                        )
                                    )
                                cases = [pair[1] for pair in raw_pairs]
                                seen_t_campaigns: set[Tuple[int, str]] = set()
                                for c_item in cases:
                                    ck_t = (int(c_item["seat"]), str(c_item["seed"]).strip())
                                    if ck_t in seen_t_campaigns:
                                        raise ValueError("duplicate campaign (seat, seed) in blunder_recovery triplets")
                                    seen_t_campaigns.add(ck_t)
                                if decl_br_seeds is not None and (
                                    len(cases) != len(decl_br_seeds)
                                    or {str(c_it["seed"]).strip() for c_it in cases} != set(decl_br_seeds)
                                ):
                                    raise ValueError("blunder_recovery triplets seeds disagree with declared seeds list")
                                has_missing_id = any(c.get("transient_alignment") == "missing_round_identity" for c in cases)
                                valid_r_raw = [float(pair[0]) for pair in raw_pairs if pair[0] is not None]
                                r_rec_raw = None if has_missing_id else (float(statistics.mean(valid_r_raw)) if valid_r_raw else None)
                                r_rec_st = "OK" if r_rec_raw is not None else "MISSING"
                                br_data = {
                                    "n_cases": len(cases),
                                    "transient_alignment": "missing_round_identity" if has_missing_id else "common_round",
                                    "mean_recovery_elasticity": round(r_rec_raw, 4) if r_rec_raw is not None else None,
                                    "enhanced_survival_rate": round(sum(1 for c in cases if c["enhanced_survived"]) / max(1, len(cases)), 4),
                                    "cases": cases,
                                }
                            except (OSError, ValueError, KeyError, TypeError) as exc:
                                br_file_err = _sanitize_str(f"blunder recovery compute error: {exc}")
                        else:
                            br_file_err = "empty or malformed blunder_recovery triplets list"
                    elif (
                        "mean_recovery_elasticity" in raw_br
                        or "recovery_elasticity" in raw_br
                        or unwrapped_br_envelope
                        or "cases" in raw_br
                        or "blunder_effective" in raw_br
                    ):
                        def _parse_round_series(raw_map: Any) -> Optional[Dict[int, float]]:
                            if not isinstance(raw_map, dict):
                                return None
                            out_pbr: Dict[int, float] = {}
                            for rk, rv in raw_map.items():
                                ks = str(rk).strip()
                                if not ks or not (ks.isdigit() or (ks.startswith("-") and ks[1:].isdigit())):
                                    return None
                                ri = int(ks)
                                if ri < 0 or str(ri) != ks:
                                    return None
                                fv = _strict_float(rv)
                                if fv is None:
                                    return None
                                out_pbr[ri] = fv
                            return out_pbr

                        def _check_terminal_consistency(c_obj: Dict[str, Any]) -> Tuple[bool, float, float, bool]:
                            be = c_obj.get("blunder_effective")
                            u_clean = _strict_float(c_obj.get("clean_score"))
                            u_loc = _strict_float(c_obj.get("blunder_local_score"))
                            u_enh = _strict_float(c_obj.get("blunder_enhanced_score"))
                            if not isinstance(be, bool) or u_clean is None or u_loc is None or u_enh is None:
                                return False, 0.0, 0.0, False
                            dmg_loc = u_clean - u_loc
                            dmg_enh = u_clean - u_enh
                            rec_gain = u_enh - u_loc
                            if be != (dmg_loc > 1e-6):
                                return False, 0.0, 0.0, False
                            if "blunder_damage_local" in c_obj:
                                bdl = _strict_float(c_obj.get("blunder_damage_local"))
                                if bdl is None or abs(bdl - dmg_loc) > 1e-9:
                                    return False, 0.0, 0.0, False
                            if "blunder_damage_enhanced" in c_obj:
                                bde = _strict_float(c_obj.get("blunder_damage_enhanced"))
                                if bde is None or abs(bde - dmg_enh) > 1e-9:
                                    return False, 0.0, 0.0, False
                            if "recovery_gain_enhanced_vs_local" in c_obj:
                                rgv = _strict_float(c_obj.get("recovery_gain_enhanced_vs_local"))
                                if rgv is None or abs(rgv - rec_gain) > 1e-9:
                                    return False, 0.0, 0.0, False
                            return True, dmg_loc, rec_gain, be

                        def _check_legacy_terminal_consistency(c_obj: Dict[str, Any]) -> Tuple[bool, Tuple[float, float, float]]:
                            be = c_obj.get("blunder_effective")
                            u_clean = _strict_float(c_obj.get("clean_score"))
                            u_loc = _strict_float(c_obj.get("blunder_local_score"))
                            u_enh = _strict_float(c_obj.get("blunder_enhanced_score"))
                            if not isinstance(be, bool) or u_clean is None or u_loc is None or u_enh is None:
                                return False, (0.0, 0.0, 0.0)
                            dmg_loc = u_clean - u_loc
                            dmg_enh = u_clean - u_enh
                            rec_gain = u_enh - u_loc
                            if abs(dmg_loc) > 1e-4 and be != (dmg_loc > 1e-6):
                                return False, (0.0, 0.0, 0.0)
                            if "blunder_damage_local" in c_obj:
                                bdl = _strict_float(c_obj.get("blunder_damage_local"))
                                if bdl is None or abs(bdl - dmg_loc) > 2e-4:
                                    return False, (0.0, 0.0, 0.0)
                            if "blunder_damage_enhanced" in c_obj:
                                bde = _strict_float(c_obj.get("blunder_damage_enhanced"))
                                if bde is None or abs(bde - dmg_enh) > 2e-4:
                                    return False, (0.0, 0.0, 0.0)
                            if "recovery_gain_enhanced_vs_local" in c_obj:
                                rgv = _strict_float(c_obj.get("recovery_gain_enhanced_vs_local"))
                                if rgv is None or abs(rgv - rec_gain) > 2e-4:
                                    return False, (0.0, 0.0, 0.0)
                            if "recovery_elasticity" in c_obj:
                                re_raw = c_obj.get("recovery_elasticity")
                                if be is True:
                                    re_v = _strict_float(re_raw)
                                    if re_v is None or dmg_loc <= 1e-6:
                                        return False, (0.0, 0.0, 0.0)
                                    exp_re = rec_gain / dmg_loc
                                    tol_re = max(5e-4, 2e-4 * (1.0 + abs(exp_re)) / max(abs(dmg_loc), 1e-3))
                                    if abs(re_v - round(exp_re, 4)) > tol_re:
                                        return False, (0.0, 0.0, 0.0)
                                elif re_raw is not None:
                                    re_v = _strict_float(re_raw)
                                    if re_v is None:
                                        return False, (0.0, 0.0, 0.0)
                                    if abs(rec_gain) <= 1e-5:
                                        if abs(re_v) > 2e-4:
                                            return False, (0.0, 0.0, 0.0)
                                    elif rec_gain > 1e-4:
                                        if re_v < 0.0 or (re_v == 0.0 and rec_gain > 0.5):
                                            return False, (0.0, 0.0, 0.0)
                                    elif rec_gain < -1e-4:
                                        if re_v > 0.0 or (re_v == 0.0 and rec_gain < -0.5):
                                            return False, (0.0, 0.0, 0.0)
                            return True, (u_clean, u_loc, u_enh)

                        def _verify_producer_case(c_obj: Any) -> Tuple[bool, Optional[float]]:
                            if not isinstance(c_obj, dict) or c_obj.get("precision_mode") != "float64_unrounded":
                                return False, None
                            term_ok, dmg_loc, rec_gain, be = _check_terminal_consistency(c_obj)
                            if not term_ok:
                                return False, None
                            if be is True:
                                if c_obj.get("transient_alignment") not in (None, "common_round"):
                                    return False, None
                                exp_re = rec_gain / dmg_loc
                                re_v = _strict_float(c_obj.get("recovery_elasticity"))
                                if re_v is None or abs(exp_re - re_v) > 1e-9:
                                    return False, None
                                return True, exp_re
                            if c_obj.get("transient_alignment") != "common_round":
                                return False, None
                            c_pbr = _parse_round_series(c_obj.get("clean_power_by_round"))
                            l_pbr = _parse_round_series(c_obj.get("blunder_local_power_by_round"))
                            if c_pbr is None or l_pbr is None:
                                return False, None
                            shared = sorted(set(c_pbr.keys()) & set(l_pbr.keys()))
                            if "shared_rounds" in c_obj:
                                sr_raw = c_obj.get("shared_rounds")
                                if not isinstance(sr_raw, list) or [_strict_int(x) for x in sr_raw] != shared:
                                    return False, None
                            best_r = max(shared, key=lambda r: (c_pbr[r] - l_pbr[r], -r)) if shared else None
                            max_gap = (c_pbr[best_r] - l_pbr[best_r]) if best_r is not None else 0.0
                            if "max_gap_round" in c_obj:
                                exp_mgr = best_r if max_gap > 1e-6 else None
                                mgr_raw = c_obj.get("max_gap_round")
                                if (mgr_raw is None) != (exp_mgr is None) or (exp_mgr is not None and _strict_int(mgr_raw) != exp_mgr):
                                    return False, None
                            if "transient_gap" in c_obj:
                                tg_raw = c_obj.get("transient_gap")
                                if max_gap > 1e-6:
                                    tg_f = _strict_float(tg_raw)
                                    if tg_f is None or abs(tg_f - max_gap) > 1e-9:
                                        return False, None
                                elif tg_raw is not None:
                                    return False, None
                            if max_gap <= 1e-6:
                                return (c_obj.get("recovery_elasticity") is None), None
                            exp_re = rec_gain / max_gap
                            re_v = _strict_float(c_obj.get("recovery_elasticity"))
                            if re_v is None or abs(exp_re - re_v) > 1e-9:
                                return False, None
                            return True, exp_re

                        def _validate_case_source_identities(c_obj: Dict[str, Any]) -> Tuple[bool, str]:
                            if c_obj.get("transient_alignment") == "duplicate_campaign_identity":
                                return False, "duplicate campaign identity in blunder_recovery case"
                            if c_obj.get("triplet_valid") is False or c_obj.get("transient_alignment") == "mismatched_campaign_identity":
                                return False, "mismatched campaign seed, seat, or blunder checkpoint in blunder_recovery case"
                            if c_obj.get("checkpoint_matched") is False:
                                return False, "mismatched blunder resume checkpoints between local and enhanced runs"
                            decl_seed = str(c_obj["seed"]).strip() if c_obj.get("seed") is not None else None
                            if "seat" in c_obj and c_obj["seat"] is not None:
                                case_decl_seat = _case_int(c_obj["seat"])
                                if case_decl_seat is None or case_decl_seat < 0:
                                    return False, "invalid seat in blunder_recovery case"
                            else:
                                case_decl_seat = manifest_default_seat
                            if seat is not None and case_decl_seat is not None and case_decl_seat != seat:
                                return False, f"CLI --seat {seat} conflicts with blunder_recovery case seat {case_decl_seat}"
                            decl_seat = seat if seat is not None else case_decl_seat
                            for sk in ("clean_seed", "blunder_local_seed", "blunder_enhanced_seed"):
                                if sk in c_obj and c_obj[sk] is not None:
                                    sv = str(c_obj[sk]).strip()
                                    if decl_seed is not None and sv != decl_seed:
                                        return False, "mismatched campaign seeds across blunder_recovery triplet"
                                    decl_seed = sv
                            f_keys = ("clean_folder", "blunder_local_folder", "blunder_enhanced_folder")
                            if any(k in c_obj for k in f_keys):
                                if not all(isinstance(c_obj.get(k), str) and c_obj[k].strip() for k in f_keys):
                                    return False, "incomplete source folder references in blunder_recovery case"
                                f_paths = [_resolve_json_member_path(c_obj[k], blunder_path, research_root) for k in f_keys]
                                f_ids: List[Dict[str, Any]] = []
                                for fp in f_paths:
                                    if fp.is_dir():
                                        fid = _folder_campaign_identity_eval(we, fp)
                                        if fid.get("sidecar_conflict"):
                                            return False, str(fid["sidecar_conflict"])
                                        if fid.get("exp_seed") is None and (fp / "rounds.tsv").is_file():
                                            m_s = re.search(r"(?:seed[_-]?|^\d{2}-)(\d{3,6})", fp.name)
                                            if m_s:
                                                fid["exp_seed"] = m_s.group(1)
                                        f_ids.append(fid)
                                    else:
                                        f_ids.append({})
                                obs_seeds = [str(fid["exp_seed"]) for fid in f_ids if fid.get("exp_seed") is not None]
                                if obs_seeds:
                                    if len(set(obs_seeds)) > 1 or (decl_seed is not None and obs_seeds[0] != decl_seed):
                                        return False, "mismatched campaign seeds in blunder_recovery source folders"
                                obs_seats = [int(fid["exp_seat"]) for fid in f_ids if fid.get("exp_seat") is not None]
                                if obs_seats:
                                    if len(set(obs_seats)) > 1 or (decl_seat is not None and obs_seats[0] != decl_seat):
                                        return False, "mismatched campaign seats in blunder_recovery source folders"
                                loc_sha = f_ids[1].get("initial_save_sha256")
                                enh_sha = f_ids[2].get("initial_save_sha256")
                                if f_paths[1].is_dir() and f_paths[2].is_dir() and (loc_sha is not None or enh_sha is not None):
                                    if loc_sha is None or loc_sha != enh_sha:
                                        return False, "mismatched blunder resume checkpoints in blunder_recovery source folders"
                                eff_pbr_seat = decl_seat if decl_seat is not None else (obs_seats[0] if obs_seats else 0)
                                tol_pbr = 1e-9 if c_obj.get("precision_mode") == "float64_unrounded" else 2e-4
                                for pbr_key, fp_idx in (("clean_power_by_round", 0), ("blunder_local_power_by_round", 1)):
                                    if pbr_key in c_obj and c_obj[pbr_key] is not None and (f_paths[fp_idx] / "rounds.tsv").is_file():
                                        sub_pbr = _parse_round_series(c_obj.get(pbr_key))
                                        if sub_pbr is None:
                                            return False, f"malformed {pbr_key} in blunder_recovery case"
                                        true_pbr = {
                                            int(r["round"]): 100.0 * int(r["cities"]) + 0.15 * int(r["strength"])
                                            for r in we.records(f_paths[fp_idx] / "rounds.tsv")
                                            if int(r["seat"]) == eff_pbr_seat
                                        }
                                        if set(sub_pbr.keys()) != set(true_pbr.keys()) or any(
                                            abs(sub_pbr[rk] - (true_pbr[rk] if c_obj.get("precision_mode") == "float64_unrounded" else round(true_pbr[rk], 4))) > tol_pbr
                                            for rk in sub_pbr
                                        ):
                                            return False, f"{pbr_key} disagrees with source folder rounds.tsv"
                            return True, ""

                        def _resolve_producer_case(c_obj: Any) -> Tuple[str, Optional[float], Optional[Dict[str, Any]], bool, str]:
                            if not isinstance(c_obj, dict):
                                return ("INVALID", None, None, False, "malformed blunder_recovery case object")
                            src_id_ok, src_id_err = _validate_case_source_identities(c_obj)
                            if not src_id_ok:
                                return ("INVALID", None, None, False, src_id_err)
                            is_unrounded_case = c_obj.get("precision_mode") == "float64_unrounded"
                            sub_scores: Tuple[float, float, float]
                            if is_unrounded_case:
                                term_ok, _, _, _ = _check_terminal_consistency(c_obj)
                                if not term_ok:
                                    return ("INVALID", None, None, False, "inconsistent terminal scores or blunder_effective branch in blunder_recovery case")
                                sub_scores = (
                                    float(_strict_float(c_obj.get("clean_score"))),  # type: ignore[arg-type]
                                    float(_strict_float(c_obj.get("blunder_local_score"))),  # type: ignore[arg-type]
                                    float(_strict_float(c_obj.get("blunder_enhanced_score"))),  # type: ignore[arg-type]
                                )
                            else:
                                leg_ok, sub_scores = _check_legacy_terminal_consistency(c_obj)
                                if not leg_ok:
                                    return ("INVALID", None, None, False, "inconsistent terminal scores or blunder_effective branch in blunder_recovery case")
                            ok_v, val_v = _verify_producer_case(c_obj)
                            if ok_v:
                                return ("OK" if val_v is not None else "OK_NONE", val_v, _round_display_floats(c_obj, 4), False, "")
                            has_folders = all(
                                isinstance(c_obj.get(k), str) and (_resolve_json_member_path(c_obj[k], blunder_path, research_root) / "rounds.tsv").is_file()
                                for k in ("clean_folder", "blunder_local_folder", "blunder_enhanced_folder")
                            )
                            has_series_keys = ("clean_power_by_round" in c_obj) or ("blunder_local_power_by_round" in c_obj)
                            if has_folders and not has_series_keys:
                                has_re_key = "recovery_elasticity" in c_obj
                                re_sub_opt: Optional[float] = None
                                if has_re_key and c_obj.get("recovery_elasticity") is not None:
                                    re_sub_opt = _strict_float(c_obj.get("recovery_elasticity"))
                                    if re_sub_opt is None:
                                        return ("INVALID", None, None, False, "non-numeric case recovery_elasticity in blunder_recovery case")
                                try:
                                    c_decl_s = _case_int(c_obj["seat"]) if ("seat" in c_obj and c_obj["seat"] is not None) else manifest_default_seat
                                    eff_c_seat = seat if seat is not None else c_decl_s
                                    r_val, disp_c = _compute_blunder_recovery_round_aligned(
                                        we,
                                        _resolve_json_member_path(c_obj["clean_folder"], blunder_path, research_root),
                                        _resolve_json_member_path(c_obj["blunder_local_folder"], blunder_path, research_root),
                                        _resolve_json_member_path(c_obj["blunder_enhanced_folder"], blunder_path, research_root),
                                        seat=eff_c_seat,
                                        submitted_scores=sub_scores,
                                        scores_are_unrounded=is_unrounded_case,
                                        reconcile_case_elasticity=(has_re_key, re_sub_opt),
                                        expected_seed=c_obj.get("seed"),
                                    )
                                    if disp_c.get("blunder_effective") != c_obj.get("blunder_effective"):
                                        return ("INVALID", None, None, True, "inconsistent terminal scores or blunder_effective branch in blunder_recovery case")
                                    if disp_c.get("transient_alignment") == "missing_round_identity":
                                        return ("MISSING_ID", None, disp_c, True, "")
                                    return ("OK" if r_val is not None else "OK_NONE", float(r_val) if r_val is not None else None, disp_c, True, "")
                                except (OSError, ValueError, KeyError, TypeError) as exc:
                                    return ("INVALID", None, None, True, _sanitize_str(f"blunder recovery recompute error: {exc}"))
                            if (
                                is_unrounded_case
                                and c_obj.get("transient_alignment") == "missing_round_identity"
                                and c_obj.get("recovery_elasticity") is None
                                and not has_series_keys
                            ):
                                term_ok, _, _, be = _check_terminal_consistency(c_obj)
                                if term_ok and be is False:
                                    return ("MISSING_ID", None, _round_display_floats(c_obj, 4), False, "")
                            if has_series_keys:
                                return ("INVALID", None, None, False, "blunder_recovery round-series witness disagrees with reported elasticity or gap")
                            return ("INVALID", None, None, False, "unverifiable blunder_recovery export lacks round-keyed series or source folders")

                        is_producer_br = (
                            unwrapped_br_envelope
                            or ("cases" in raw_br)
                            or ("blunder_effective" in raw_br)
                            or ("precision_mode" in raw_br)
                            or ("transient_alignment" in raw_br)
                            or ("clean_score" in raw_br)
                            or ("blunder_local_score" in raw_br)
                            or ("blunder_enhanced_score" in raw_br)
                            or ("blunder_damage_local" in raw_br)
                            or ("recovery_gain_enhanced_vs_local" in raw_br)
                            or ("trough_recovery_enhanced" in raw_br)
                            or ("clean_power_by_round" in raw_br)
                            or ("blunder_local_power_by_round" in raw_br)
                            or ("clean_folder" in raw_br)
                        )
                        if is_producer_br:
                            is_batch_producer_br = (
                                ("cases" in raw_br)
                                or ("n_cases" in raw_br)
                                or ("mean_recovery_elasticity" in raw_br and "blunder_effective" not in raw_br)
                                or (unwrapped_br_envelope and "blunder_effective" not in raw_br and "recovery_elasticity" not in raw_br)
                            )
                            if is_batch_producer_br:
                                if "cases" not in raw_br or not isinstance(raw_br.get("cases"), list):
                                    br_file_err = "missing or non-list blunder_recovery cases in producer batch"
                                elif not raw_br["cases"]:
                                    br_file_err = "empty blunder_recovery cases list"
                                elif "n_cases" in raw_br and _strict_int(raw_br.get("n_cases")) != len(raw_br["cases"]):
                                    br_file_err = f"blunder_recovery n_cases ({_safe_str_val(raw_br.get('n_cases'))}) disagrees with cases length ({len(raw_br['cases'])})"
                                elif not all(isinstance(c_it, dict) for c_it in raw_br["cases"]):
                                    br_file_err = "malformed blunder_recovery case object"
                                else:
                                    is_unrounded_batch = raw_br.get("precision_mode") == "float64_unrounded"
                                    if "enhanced_survival_rate" in raw_br and all("enhanced_survived" in c_it for c_it in raw_br["cases"]):
                                        esr_sub = _strict_float(raw_br.get("enhanced_survival_rate"))
                                        if esr_sub is None or not all(isinstance(c_it.get("enhanced_survived"), bool) for c_it in raw_br["cases"]):
                                            br_file_err = "invalid enhanced_survival_rate or per-case enhanced_survived in blunder_recovery batch"
                                        else:
                                            exp_esr = sum(1 for c_it in raw_br["cases"] if c_it["enhanced_survived"]) / len(raw_br["cases"])
                                            tol_esr = 1e-9 if is_unrounded_batch else 2e-4
                                            cmp_esr = exp_esr if is_unrounded_batch else round(exp_esr, 4)
                                            if abs(esr_sub - cmp_esr) > tol_esr:
                                                br_file_err = "enhanced_survival_rate disagrees with submitted per-case survival flags"
                                    if br_file_err is None:
                                        seen_b_campaigns: set[Tuple[int, str]] = set()
                                        seen_b_folders: set[str] = set()
                                        for c_it in raw_br["cases"]:
                                            if c_it.get("seed") is not None and str(c_it["seed"]).strip():
                                                cs_decl = (
                                                    _case_int(c_it["seat"])
                                                    if ("seat" in c_it and c_it["seat"] is not None)
                                                    else manifest_default_seat
                                                )
                                                cs_eff = (
                                                    cs_decl
                                                    if cs_decl is not None
                                                    else (seat if seat is not None else 0)
                                                )
                                                if cs_eff is None or cs_eff < 0:
                                                    br_file_err = "invalid seat in blunder_recovery batch case"
                                                    break
                                                ck_b = (cs_eff, str(c_it["seed"]).strip())
                                                if ck_b in seen_b_campaigns:
                                                    br_file_err = "duplicate campaign (seat, seed) in blunder_recovery batch"
                                                    break
                                                seen_b_campaigns.add(ck_b)
                                            for fk in ("clean_folder", "blunder_local_folder", "blunder_enhanced_folder"):
                                                if isinstance(c_it.get(fk), str) and c_it[fk].strip():
                                                    nfk = os.path.normcase(os.path.abspath(str(_resolve_json_member_path(c_it[fk], blunder_path, research_root))))
                                                    if nfk in seen_b_folders:
                                                        br_file_err = "duplicate campaign folder in blunder_recovery batch"
                                                        break
                                                    seen_b_folders.add(nfk)
                                            if br_file_err is not None:
                                                break
                                    if br_file_err is None:
                                        if raw_br.get("transient_alignment") == "duplicate_campaign_identity":
                                            br_file_err = "duplicate campaign identity in blunder_recovery batch"
                                        elif raw_br.get("transient_alignment") == "mismatched_declared_seeds":
                                            br_file_err = "blunder_recovery cases disagree with declared seeds list"
                                        elif raw_br.get("triplet_valid") is False or raw_br.get("transient_alignment") == "mismatched_campaign_identity":
                                            br_file_err = "mismatched campaign seed, seat, or blunder checkpoint in blunder_recovery batch"
                                        elif decl_br_seeds is not None and (
                                            len(raw_br["cases"]) != len(decl_br_seeds)
                                            or {str(c_it.get("seed", "")).strip() for c_it in raw_br["cases"]} != set(decl_br_seeds)
                                        ):
                                            br_file_err = "blunder_recovery cases disagree with declared seeds list"
                                        elif raw_br.get("transient_alignment") == "missing_round_identity":
                                            if raw_br.get("mean_recovery_elasticity") is not None:
                                                br_file_err = "inconsistent missing_round_identity batch summary"
                                        else:
                                            sub_vals: List[float] = []
                                            sub_ok = True
                                            for c_it in raw_br["cases"]:
                                                if "recovery_elasticity" not in c_it:
                                                    sub_ok = False
                                                    break
                                                cre = c_it.get("recovery_elasticity")
                                                if cre is not None:
                                                    cfv = _strict_float(cre)
                                                    if cfv is None:
                                                        sub_ok = False
                                                        break
                                                    sub_vals.append(cfv)
                                            if not sub_ok:
                                                br_file_err = "missing or non-numeric case recovery_elasticity in blunder_recovery batch"
                                            elif sub_vals:
                                                m_sub = _strict_float(raw_br.get("mean_recovery_elasticity"))
                                                if is_unrounded_batch:
                                                    if m_sub is None or abs(float(statistics.mean(sub_vals)) - m_sub) > 1e-9:
                                                        br_file_err = "mean_recovery_elasticity disagrees with submitted per-case elasticities"
                                                else:
                                                    exp_sub_legacy = round(float(statistics.mean(sub_vals)), 4)
                                                    if m_sub is None or abs(m_sub - exp_sub_legacy) > 2e-4:
                                                        br_file_err = "mean_recovery_elasticity disagrees with submitted per-case elasticities"
                                            elif raw_br.get("mean_recovery_elasticity") is not None:
                                                br_file_err = "non-null mean_recovery_elasticity with zero valid cases"
                                    if br_file_err is None:
                                        resolved = [_resolve_producer_case(c_it) for c_it in raw_br["cases"]]
                                        bad_c = next((item for item in resolved if item[0] == "INVALID"), None)
                                        if bad_c is not None:
                                            br_file_err = bad_c[4]
                                        else:
                                            has_missing_id = any(item[0] == "MISSING_ID" for item in resolved)
                                            recomputed_any = any(item[3] for item in resolved)
                                            valid_r_raw = [float(item[1]) for item in resolved if item[0] == "OK" and item[1] is not None]
                                            if not recomputed_any:
                                                if not is_unrounded_batch:
                                                    br_file_err = "legacy blunder_recovery export lacks float64_unrounded precision"
                                                elif has_missing_id:
                                                    if raw_br.get("transient_alignment") != "missing_round_identity" or raw_br.get("mean_recovery_elasticity") is not None:
                                                        br_file_err = "inconsistent missing_round_identity batch summary"
                                                else:
                                                    if raw_br.get("transient_alignment") != "common_round":
                                                        br_file_err = "unverifiable blunder_recovery batch lacks common_round alignment"
                                                    elif valid_r_raw:
                                                        exp_mean = float(statistics.mean(valid_r_raw))
                                                        m_re = _strict_float(raw_br.get("mean_recovery_elasticity"))
                                                        if m_re is None or abs(exp_mean - m_re) > 1e-9:
                                                            br_file_err = "mean_recovery_elasticity disagrees with verified per-case elasticities"
                                                    elif raw_br.get("mean_recovery_elasticity") is not None:
                                                        br_file_err = "non-null mean_recovery_elasticity with zero valid cases"
                                            if br_file_err is None:
                                                r_rec_raw = None if has_missing_id else (float(statistics.mean(valid_r_raw)) if valid_r_raw else None)
                                                r_rec_st = "OK" if r_rec_raw is not None else "MISSING"
                                                if recomputed_any:
                                                    cases_disp = [item[2] for item in resolved if item[2] is not None]
                                                    br_data = {
                                                        "n_cases": len(cases_disp),
                                                        "transient_alignment": "missing_round_identity" if has_missing_id else "common_round",
                                                        "mean_recovery_elasticity": round(r_rec_raw, 4) if r_rec_raw is not None else None,
                                                        "enhanced_survival_rate": round(sum(1 for c in cases_disp if c.get("enhanced_survived")) / max(1, len(cases_disp)), 4),
                                                        "cases": cases_disp,
                                                    }
                                                else:
                                                    br_data = _round_display_floats(raw_br, 4)
                            else:
                                st_s, val_s, disp_s, _, err_s = _resolve_producer_case(raw_br)
                                if st_s == "INVALID":
                                    br_file_err = err_s
                                elif st_s in ("MISSING_ID", "OK_NONE") or val_s is None:
                                    br_data = disp_s
                                    r_rec_raw = None
                                    r_rec_st = "MISSING"
                                else:
                                    br_data = disp_s
                                    r_rec_raw = float(val_s)
                                    r_rec_st = "OK"
                        else:
                            if seat is not None and manifest_default_seat is not None and manifest_default_seat != seat:
                                br_file_err = f"CLI --seat {seat} conflicts with blunder_recovery seat {manifest_default_seat}"
                            else:
                                br_data = raw_br
                                r_rec_st, r_rec_raw, rec_parse_err = _parse_metric_num(raw_br, ("mean_recovery_elasticity", "recovery_elasticity"))
                                if r_rec_st == "INVALID":
                                    br_file_err = rec_parse_err
                    else:
                        br_file_err = "unrecognized blunder recovery schema"

    def _parse_prob_vec(vec: Any, *, require_int_sum: bool = True) -> Tuple[Optional[List[float]], Optional[str]]:
        if not isinstance(vec, list) or len(vec) == 0:
            return None, "empty or non-list probability vector"
        out_v: List[float] = []
        for item in vec:
            fv = _strict_float(item)
            if fv is None or fv < -1e-12 or fv > 1.0 + 1e-12:
                return None, "probability outside [0, 1] or non-numeric"
            out_v.append(min(1.0, max(0.0, fv)))
        if require_int_sum:
            tot = sum(out_v)
            k_pops = max(1, int(round(tot)))
            if tot < 0.999 or abs(tot - k_pops) > 1e-3:
                return None, f"probability sum ({tot:.6f}) does not normalize to K={k_pops} population(s)"
        return out_v, None

    def _parse_marginals_list(margs_raw: Any) -> Tuple[Optional[List[List[float]]], Optional[str]]:
        if not isinstance(margs_raw, list) or len(margs_raw) == 0:
            return None, "empty or non-list marginals"
        out_m: List[List[float]] = []
        for m_row in margs_raw:
            pv, perr = _parse_prob_vec(m_row, require_int_sum=False)
            if pv is None or perr is not None:
                return None, perr or "invalid marginal row"
            s_m = sum(pv)
            if abs(s_m - 1.0) > 1e-3:
                return None, f"marginal row sum ({s_m:.6f}) != 1.0"
            out_m.append(pv)
        return out_m, None

    max_pi_raw: Optional[float] = None
    min_pi_raw: Optional[float] = None
    pi_err: Optional[str] = ar_file_err
    nti_raw: Optional[float] = None
    nti_err: Optional[str] = ar_file_err
    sink_scc_size: Optional[int] = None

    if ar_data is not None:
        ar_blk: Optional[Dict[str, Any]] = None
        if "alpha_rank" in ar_data and ar_data["alpha_rank"] is not None:
            if not isinstance(ar_data["alpha_rank"], dict):
                pi_err = "malformed alpha_rank block"
            else:
                ar_blk = ar_data["alpha_rank"]
        elif "pi" in ar_data:
            ar_blk = ar_data
        elif isinstance(ar_data.get("two_population_relative_margin"), dict) and isinstance(
            ar_data["two_population_relative_margin"].get("alpha_rank_a10"), dict
        ):
            ar_blk = ar_data["two_population_relative_margin"]["alpha_rank_a10"]

        if ar_blk is not None and pi_err is None:
            pi_vals: Optional[List[float]] = None
            if "raw_solver" in ar_blk and ar_blk["raw_solver"] is not None:
                rs = ar_blk["raw_solver"]
                if not isinstance(rs, dict) or "marginals" not in rs:
                    pi_err = "malformed raw_solver block"
                else:
                    margs, merr = _parse_marginals_list(rs["marginals"])
                    if margs is None:
                        pi_err = merr
                    else:
                        flat_m = [v for m_row in margs for v in m_row]
                        if "pi" in ar_blk and ar_blk["pi"] is not None:
                            exp_pi, eerr = _parse_prob_vec(ar_blk["pi"])
                            if exp_pi is None:
                                pi_err = eerr
                            elif len(exp_pi) != len(flat_m) or any(abs(a - b) > 1e-5 for a, b in zip(exp_pi, flat_m)):
                                pi_err = "alpha_rank.pi disagrees with raw_solver.marginals"
                        if pi_err is None:
                            pi_vals = flat_m
            elif "marginals" in ar_blk and ar_blk["marginals"] is not None:
                margs, merr = _parse_marginals_list(ar_blk["marginals"])
                if margs is None:
                    pi_err = merr
                else:
                    flat_m = [v for m_row in margs for v in m_row]
                    if len(margs) == 1 and "pi" in ar_blk and ar_blk["pi"] is not None:
                        exp_pi, eerr = _parse_prob_vec(ar_blk["pi"])
                        if exp_pi is None:
                            pi_err = eerr
                        elif len(exp_pi) != len(flat_m) or any(abs(a - b) > 1e-5 for a, b in zip(exp_pi, flat_m)):
                            pi_err = "single-pop pi disagrees with marginals"
                    elif len(margs) >= 2 and "pi" in ar_blk and ar_blk["pi"] is not None and isinstance(ar_blk.get("profiles"), list):
                        j_pi, jerr = _parse_prob_vec(ar_blk["pi"], require_int_sum=False)
                        profs = ar_blk["profiles"]
                        if j_pi is None or abs(sum(j_pi) - 1.0) > 1e-3 or len(j_pi) != len(profs):
                            pi_err = jerr or "invalid multi-pop joint pi/profiles"
                        else:
                            recomp = [[0.0] * len(m_row) for m_row in margs]
                            for p_w, prof in zip(j_pi, profs):
                                if not isinstance(prof, list) or len(prof) != len(margs):
                                    pi_err = "malformed multi-pop profile entry"
                                    break
                                for k_idx, s_idx in enumerate(prof):
                                    si = _strict_int(s_idx)
                                    if si is None or si < 0 or si >= len(recomp[k_idx]):
                                        pi_err = "out-of-bounds multi-pop profile index"
                                        break
                                    recomp[k_idx][si] += p_w
                                if pi_err is not None:
                                    break
                            if pi_err is None:
                                for k_idx in range(len(margs)):
                                    if any(abs(recomp[k_idx][si] - margs[k_idx][si]) > 1e-4 for si in range(len(margs[k_idx]))):
                                        pi_err = "multi-pop marginals disagree with joint pi"
                                        break
                    if pi_err is None:
                        pi_vals = flat_m
            elif "pi" in ar_blk and ar_blk["pi"] is not None:
                pi_vals, pi_err = _parse_prob_vec(ar_blk["pi"])
            elif "pi" in ar_blk and ar_blk["pi"] is None:
                pi_err = "null alpha_rank.pi"

            if pi_vals is not None and pi_err is None:
                max_pi_raw = max(pi_vals)
                min_pi_raw = min(pi_vals)

        hodge_blk: Optional[Dict[str, Any]] = None
        if "hodge" in ar_data and ar_data["hodge"] is not None:
            if not isinstance(ar_data["hodge"], dict):
                nti_err = "malformed hodge block"
            else:
                hodge_blk = ar_data["hodge"]
        elif isinstance(ar_data.get("symmetric_single_population"), dict) and isinstance(
            ar_data["symmetric_single_population"].get("hodge_raw_margin"), dict
        ):
            hodge_blk = ar_data["symmetric_single_population"]["hodge_raw_margin"]

        if nti_err is None:
            if hodge_blk is not None and "nti" in hodge_blk:
                nv = _strict_float(hodge_blk["nti"])
                if nv is None or nv < -1e-9 or nv > 1.0 + 1e-6:
                    nti_err = "invalid or out-of-range hodge.nti"
                else:
                    nti_raw = min(1.0, max(0.0, nv))
                    if "cyclic_norm" in hodge_blk and "skew_norm" in hodge_blk and hodge_blk["cyclic_norm"] is not None and hodge_blk["skew_norm"] is not None:
                        cn = _strict_float(hodge_blk["cyclic_norm"])
                        sn = _strict_float(hodge_blk["skew_norm"])
                        if cn is None or sn is None or cn < -1e-9 or sn < -1e-9:
                            nti_err = "invalid hodge cyclic_norm/skew_norm"
                        elif sn > 1e-12 and abs(nti_raw - (cn / sn)) > 1e-4:
                            nti_err = f"hodge.nti ({nti_raw:.6f}) disagrees with cyclic_norm/skew_norm ({cn / sn:.6f})"
            elif "nti" in ar_data and ar_data["nti"] is not None:
                nv = _strict_float(ar_data["nti"])
                if nv is None or nv < -1e-9 or nv > 1.0 + 1e-6:
                    nti_err = "invalid or out-of-range nti"
                else:
                    nti_raw = min(1.0, max(0.0, nv))

        sccs_blk = ar_data.get("sink_sccs")
        if sccs_blk is None and isinstance(ar_data.get("two_population_relative_margin"), dict):
            sccs_blk = ar_data["two_population_relative_margin"].get("tarjan_sink_sccs")
        sccs = sccs_blk.get("sink_sccs") if isinstance(sccs_blk, dict) else None
        if isinstance(sccs, list) and sccs:
            sizes = [_strict_int(c.get("size", 0)) for c in sccs if isinstance(c, dict)]
            if all(sz is not None and sz >= 0 for sz in sizes):
                sink_scc_size = sum(int(sz) for sz in sizes if sz is not None)

    max_pi = round(max_pi_raw, 4) if max_pi_raw is not None else None
    min_pi = round(min_pi_raw, 4) if min_pi_raw is not None else None
    nti = round(nti_raw, 4) if nti_raw is not None else None
    r_rec = round(r_rec_raw, 4) if r_rec_raw is not None else None

    meta9_loss = meta9_violations = None
    if meta9_data is not None:
        hm = meta9_data.get("hernandez_metagame") or {}
        if isinstance(hm, dict) and "total_loss" in hm:
            tl = _strict_float(hm["total_loss"])
            vc = _strict_int(hm.get("violation_count", 0))
            if tl is not None and vc is not None:
                meta9_loss = round(tl, 6)
                meta9_violations = vc

    max_pi_limit = float(gates_cfg["d6_max_alpha_rank_pi"])
    min_pi_limit = float(gates_cfg["d6_min_alpha_rank_pi"])
    min_nti_limit = float(gates_cfg["d6_min_hodge_nti"])
    min_rec_limit = float(gates_cfg["d6_min_recovery_elasticity"])

    max_pi_passed: Optional[bool] = False if pi_err is not None else ((max_pi_raw <= max_pi_limit) if max_pi_raw is not None else None)
    min_pi_passed: Optional[bool] = False if pi_err is not None else ((min_pi_raw >= min_pi_limit) if min_pi_raw is not None else None)
    nti_passed: Optional[bool] = False if nti_err is not None else ((nti_raw >= min_nti_limit) if nti_raw is not None else None)
    rec_passed: Optional[bool] = False if br_file_err is not None else ((r_rec_raw >= min_rec_limit) if r_rec_raw is not None else None)

    gates = [
        _gate(
            "D6_alpha_rank_max_pi", dim_name, "max_alpha_rank_pi", max_pi,
            f"<= {gates_cfg['d6_max_alpha_rank_pi']}",
            max_pi_passed,
            f"{pi_err}; anti-dominance cap" if pi_err else "anti-dominance cap",
        ),
        _gate(
            "D6_alpha_rank_min_pi", dim_name, "min_alpha_rank_pi", min_pi,
            f">= {gates_cfg['d6_min_alpha_rank_pi']}",
            min_pi_passed,
            f"{pi_err}; anti-zero-trap floor" if pi_err else "anti-zero-trap floor",
        ),
        _gate(
            "D6_hodge_nti", dim_name, "hodge_nti", nti,
            f">= {gates_cfg['d6_min_hodge_nti']}",
            nti_passed,
            f"{nti_err}; sink_scc_size={sink_scc_size}" if nti_err else f"sink_scc_size={sink_scc_size}",
        ),
        _gate(
            "D6_blunder_recovery", dim_name, "mean_recovery_elasticity", r_rec,
            f">= {gates_cfg['d6_min_recovery_elasticity']}",
            rec_passed,
            f"{br_file_err}; Gomme & Bartle R_rec" if br_file_err else "Gomme & Bartle R_rec",
        ),
    ]
    metrics = {
        "max_alpha_rank_pi": max_pi,
        "min_alpha_rank_pi": min_pi,
        "hodge_nti": nti,
        "sink_scc_size": sink_scc_size,
        "metagame_9power_loss": meta9_loss,
        "metagame_9power_violations": meta9_violations,
        "mean_recovery_elasticity": r_rec,
        "blunder_recovery": br_data,
    }
    return {"dimension": dim_name, "status": _rollup_status(gates), "metrics": metrics, "gates": gates}
