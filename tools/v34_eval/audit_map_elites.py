"""Technical Audit D evaluator: MAP-Elites Quality-Diversity Doctrine Archive."""
from __future__ import annotations

import itertools
import math
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

from .common import (
    _fmt_int_safe,
    _gate,
    _read_json_checked,
    _rollup_status,
    _safe_int_ratio,
    _safe_str_val,
    _sanitize_str,
    _strict_float,
    _strict_int,
)


_PRODUCER_QUADRANT_ARCHETYPES: Tuple[Tuple[str, Tuple[float, float], Tuple[Tuple[float, float], Tuple[float, float]]], ...] = (
    ("continental_push", (0.82, 0.22), ((0.50, 1.00), (0.00, 0.50))),
    ("defensive_depth", (0.20, 0.25), ((0.00, 0.50), (0.00, 0.55))),
    ("maritime_flank", (0.78, 0.78), ((0.45, 1.00), (0.50, 1.00))),
    ("coalition_support", (0.25, 0.78), ((0.00, 0.55), (0.50, 1.00))),
)


def _elite_rec_matches(a: Dict[str, Any], b: Dict[str, Any], tol: float = 1e-9) -> bool:
    """Compare two producer elite records across genome, bd, and fitness."""
    has_g_a = "genome" in a and a["genome"] is not None
    has_g_b = "genome" in b and b["genome"] is not None
    has_bd_a = "bd" in a and a["bd"] is not None
    has_bd_b = "bd" in b and b["bd"] is not None
    if not (has_g_a or has_bd_a) or not (has_g_b or has_bd_b):
        return False
    if has_g_a or has_g_b:
        if not (has_g_a and has_g_b and isinstance(a["genome"], list) and isinstance(b["genome"], list)):
            return False
        if len(a["genome"]) == 0 or len(a["genome"]) != len(b["genome"]):
            return False
        for x, y in zip(a["genome"], b["genome"]):
            fx, fy = _strict_float(x), _strict_float(y)
            if fx is None or fy is None or abs(fx - fy) > tol:
                return False
    if has_bd_a or has_bd_b:
        if not (has_bd_a and has_bd_b and isinstance(a["bd"], list) and isinstance(b["bd"], list)):
            return False
        if len(a["bd"]) < 2 or len(a["bd"]) != len(b["bd"]):
            return False
        for x, y in zip(a["bd"], b["bd"]):
            fx, fy = _strict_float(x), _strict_float(y)
            if fx is None or fy is None or abs(fx - fy) > tol:
                return False
    has_f_a = "fitness" in a and a["fitness"] is not None
    has_f_b = "fitness" in b and b["fitness"] is not None
    if has_f_a or has_f_b:
        if not (has_f_a and has_f_b):
            return False
        fa, fb = _strict_float(a["fitness"]), _strict_float(b["fitness"])
        if fa is None or fb is None or abs(fa - fb) > tol:
            return False
    return True


def _recompute_quadrant_archetypes(
    cells_by_id: Dict[str, Dict[str, Any]],
    min_bd_dist: float = 0.20,
    top_k_per_quad: int = 8,
) -> Optional[Dict[str, Dict[str, Any]]]:
    """Replicate tools/map_elites_doctrines.py::extract_quadrant_archetypes exactly."""
    if not cells_by_id:
        return None
    elites: List[Dict[str, Any]] = []
    for cid, rec in cells_by_id.items():
        if not isinstance(rec, dict) or not isinstance(rec.get("bd"), list) or len(rec["bd"]) < 2:
            return None
        if not isinstance(rec.get("genome"), list) or len(rec["genome"]) == 0:
            return None
        fit = _strict_float(rec.get("fitness"))
        b0 = _strict_float(rec["bd"][0])
        b1 = _strict_float(rec["bd"][1])
        if fit is None or b0 is None or b1 is None:
            return None
        parsed_bd = [_strict_float(v) for v in rec["bd"]]
        if any(v is None for v in parsed_bd):
            return None
        elites.append({
            "cell": str(rec.get("cell", cid)),
            "genome": list(rec["genome"]),
            "bd": [float(v) for v in parsed_bd if v is not None],
            "fitness": float(fit),
        })

    cand_lists: List[List[Dict[str, Any]]] = []
    for _, ideal, ((xlo, xhi), (ylo, yhi)) in _PRODUCER_QUADRANT_ARCHETYPES:
        in_quad = [
            e for e in elites
            if (xlo - 1e-9) <= e["bd"][0] <= (xhi + 1e-9)
            and (ylo - 1e-9) <= e["bd"][1] <= (yhi + 1e-9)
        ]
        pool = in_quad if in_quad else elites
        scored = sorted(
            pool,
            key=lambda e: e["fitness"] - 0.35 * math.hypot(e["bd"][0] - ideal[0], e["bd"][1] - ideal[1]),
            reverse=True,
        )
        cand_lists.append(scored[:top_k_per_quad])

    best_combo: Optional[Tuple[Dict[str, Any], ...]] = None
    best_obj = -float("inf")
    for combo in itertools.product(*cand_lists):
        ok = True
        for i in range(4):
            for j in range(i + 1, 4):
                if combo[i]["cell"] == combo[j]["cell"]:
                    ok = False
                    break
                if math.hypot(combo[i]["bd"][0] - combo[j]["bd"][0], combo[i]["bd"][1] - combo[j]["bd"][1]) < min_bd_dist:
                    ok = False
                    break
            if not ok:
                break
        if not ok:
            continue
        obj = sum(
            combo[i]["fitness"] - 0.20 * math.hypot(combo[i]["bd"][0] - _PRODUCER_QUADRANT_ARCHETYPES[i][1][0], combo[i]["bd"][1] - _PRODUCER_QUADRANT_ARCHETYPES[i][1][1])
            for i in range(4)
        )
        if obj > best_obj:
            best_obj = obj
            best_combo = combo

    if best_combo is None:
        chosen: List[Dict[str, Any]] = []
        for idx in range(4):
            pool = cand_lists[idx]
            pick = max(
                pool,
                key=lambda e: (
                    min((math.hypot(e["bd"][0] - c["bd"][0], e["bd"][1] - c["bd"][1]) for c in chosen), default=1.0),
                    e["fitness"],
                ),
            )
            chosen.append(pick)
        best_combo = tuple(chosen)

    names = [q[0] for q in _PRODUCER_QUADRANT_ARCHETYPES]
    return {names[i]: best_combo[i] for i in range(4)}


def eval_audit_map_elites(me_source: Optional[Path], gates_cfg: Dict[str, Any]) -> Dict[str, Any]:
    name = "Audit D: MAP-Elites QD Doctrine Archive"
    arch_data: Optional[Dict[str, Any]] = None
    arches_data: Optional[Dict[str, Any]] = None
    val_data: Optional[Dict[str, Any]] = None
    all_evals_data: Optional[List[Any]] = None
    malformed_reason: Optional[str] = None

    if me_source is not None and me_source.is_dir():
        for fn, target_name in (("archive.json", "arch"), ("archetypes.json", "arches"), ("validation_report.json", "val")):
            found, obj, err = _read_json_checked(me_source / fn)
            if not found:
                continue
            if err is not None or not isinstance(obj, dict):
                malformed_reason = f"{fn}: {err or 'malformed JSON root'}"
                break
            if target_name == "arch":
                arch_data = obj
            elif target_name == "arches":
                arches_data = obj
            else:
                val_data = obj
        if malformed_reason is None:
            ev_found, ev_obj, ev_err = _read_json_checked(me_source / "all_evaluations.json")
            if ev_found:
                if ev_err is not None or not isinstance(ev_obj, list):
                    malformed_reason = f"all_evaluations.json: {ev_err or 'malformed JSON array'}"
                else:
                    all_evals_data = ev_obj
    elif me_source is not None and me_source.is_file():
        found, raw, err = _read_json_checked(me_source)
        if found:
            if err is not None or not isinstance(raw, dict):
                malformed_reason = err or "malformed JSON root"
            else:
                if "archive" in raw and raw["archive"] is not None and not isinstance(raw["archive"], dict):
                    malformed_reason = "malformed archive block"
                elif "archetypes_summary" in raw and raw["archetypes_summary"] is not None and not isinstance(raw["archetypes_summary"], dict):
                    malformed_reason = "malformed archetypes_summary block"
                elif "validation" in raw and raw["validation"] is not None and not isinstance(raw["validation"], dict):
                    malformed_reason = "malformed validation block"
                elif "all_evaluations" in raw and raw["all_evaluations"] is not None and not isinstance(raw["all_evaluations"], list):
                    malformed_reason = "malformed all_evaluations block"
                else:
                    arch_data = raw.get("archive", raw) if isinstance(raw.get("archive", raw), dict) else None
                    arches_data = raw.get("archetypes_summary", raw) if isinstance(raw.get("archetypes_summary", raw), dict) else None
                    val_data = raw.get("validation") if isinstance(raw.get("validation"), dict) else None
                    if isinstance(raw.get("all_evaluations"), list):
                        all_evals_data = raw["all_evaluations"]

    if malformed_reason is not None:
        gates = [
            _gate("AuditD_coverage", name, "coverage", None, f">= {gates_cfg['audit_d_min_coverage']}", False, malformed_reason),
            _gate("AuditD_bd_separation", name, "min_pairwise_bd_distance", None, f">= {gates_cfg['audit_d_min_bd_separation']}", False, malformed_reason),
            _gate("AuditD_archetypes", name, "distinct_archetypes", None, ">= 4", False, malformed_reason),
        ]
        return {"dimension": name, "status": "FAIL", "metrics": {}, "gates": gates}

    if arch_data is None and arches_data is None:
        gates = [
            _gate("AuditD_coverage", name, "coverage", None, f">= {gates_cfg['audit_d_min_coverage']}", None),
            _gate("AuditD_bd_separation", name, "min_pairwise_bd_distance", None, f">= {gates_cfg['audit_d_min_bd_separation']}", None),
            _gate("AuditD_archetypes", name, "distinct_archetypes", None, ">= 4", None),
        ]
        return {"dimension": name, "status": "PENDING", "metrics": {}, "gates": gates}

    def _grid_cell_from_bd(b0: float, b1: float, gb_n: int) -> str:
        c0 = min(1.0, max(0.0, b0))
        c1 = min(1.0, max(0.0, b1))
        if gb_n <= 1_000_000_000:
            bx = min(gb_n - 1, max(0, int(c0 * gb_n)))
            by = min(gb_n - 1, max(0, int(c1 * gb_n)))
        else:
            n0, d0 = c0.as_integer_ratio()
            n1, d1 = c1.as_integer_ratio()
            bx = min(gb_n - 1, max(0, (n0 * gb_n) // d0))
            by = min(gb_n - 1, max(0, (n1 * gb_n) // d1))
        return f"{_fmt_int_safe(bx)},{_fmt_int_safe(by)}" if (bx.bit_length() > 200 or by.bit_length() > 200) else f"{bx},{by}"

    def _parse_grid_key(kstr: str, gb_n: int) -> Optional[str]:
        parts = kstr.split(",")
        if len(parts) != 2:
            return None
        p0, p1 = parts[0], parts[1]
        if not (p0 and p1 and p0.isascii() and p0.isdigit() and p1.isascii() and p1.isdigit()):
            return None
        try:
            bx, by = int(p0), int(p1)
        except (ValueError, OverflowError):
            return None
        if bx < 0 or by < 0 or bx >= gb_n or by >= gb_n:
            return None
        canon = f"{bx},{by}" if (bx.bit_length() <= 200 and by.bit_length() <= 200) else None
        if canon is not None and canon != kstr:
            return None
        return kstr

    cov_raw: Optional[float] = None
    cov_errors: List[str] = []
    qd_score: Optional[float] = None
    archive_producer_cells: Dict[str, Dict[str, Any]] = {}
    eff_is_grid2d = False
    grid_bins_val: Optional[int] = None
    cvt_k_val: Optional[int] = None
    mode: Any = None
    cvt_centroids: List[Tuple[float, float, float]] = []
    decl_total_evals: Optional[int] = None

    if arch_data is not None:
        m_blk_raw = arch_data.get("metrics") if "metrics" in arch_data else (arch_data.get("summary") if "summary" in arch_data else arch_data)
        if m_blk_raw is not None and not isinstance(m_blk_raw, dict):
            cov_errors.append("malformed archive summary/metrics block")
            m_blk: Dict[str, Any] = {}
        else:
            m_blk = m_blk_raw if isinstance(m_blk_raw, dict) else arch_data

        for te_src in (arch_data, m_blk):
            if isinstance(te_src, dict) and "total_evaluations" in te_src and te_src["total_evaluations"] is not None:
                tev = _strict_int(te_src["total_evaluations"])
                if tev is None or tev < 0:
                    cov_errors.append("invalid total_evaluations")
                else:
                    decl_total_evals = tev
                break

        # Parse structural grid/cvt capacity first so cell keys and bd assignments can be validated against it.
        decl_cap: Optional[int] = None
        for ckey in ("capacity", "total_cells"):
            if ckey in m_blk and m_blk[ckey] is not None:
                cv_cap = _strict_int(m_blk[ckey])
                if cv_cap is None or cv_cap <= 0:
                    cov_errors.append(f"invalid non-positive {ckey}")
                else:
                    decl_cap = cv_cap
                break

        struct_cap: Optional[int] = None
        mode = arch_data.get("mode")
        if mode == "cvt3d" and "cvt_k" in arch_data and arch_data["cvt_k"] is not None:
            ck = _strict_int(arch_data["cvt_k"])
            if ck is None or ck <= 0:
                cov_errors.append("invalid non-positive cvt_k")
            else:
                cvt_k_val = ck
                struct_cap = ck
        elif "grid_bins" in arch_data and arch_data["grid_bins"] is not None:
            gb = _strict_int(arch_data["grid_bins"])
            if gb is None or gb <= 0:
                cov_errors.append("invalid non-positive grid_bins")
            else:
                grid_bins_val = gb
                struct_cap = gb * gb
        elif "cvt_k" in arch_data and arch_data["cvt_k"] is not None:
            ck = _strict_int(arch_data["cvt_k"])
            if ck is None or ck <= 0:
                cov_errors.append("invalid non-positive cvt_k")
            else:
                cvt_k_val = ck
                struct_cap = ck

        if decl_cap is not None and struct_cap is not None and decl_cap != struct_cap:
            cov_errors.append(
                f"declared capacity ({_fmt_int_safe(decl_cap)}) disagrees with grid/cvt capacity ({_fmt_int_safe(struct_cap)})"
            )

        # Parse optional CVT centroids for cvt3d descriptor reconciliation.
        if mode == "cvt3d" and isinstance(arch_data.get("centroids"), list):
            for c_row in arch_data["centroids"]:
                if isinstance(c_row, list) and len(c_row) >= 3:
                    c_xyz = [_strict_float(c_row[0]), _strict_float(c_row[1]), _strict_float(c_row[2])]
                    if all(v is not None for v in c_xyz):
                        cvt_centroids.append((float(c_xyz[0]), float(c_xyz[1]), float(c_xyz[2])))  # type: ignore[arg-type]

        eff_is_grid2d = (mode == "grid2d") or (mode is None and grid_bins_val is not None)

        # Reconcile raw occupied cells/elites: count distinct valid cells and reject duplicates/key-vs-cell-vs-bd mismatches.
        raw_filled: Optional[int] = None
        coll_name: Optional[str] = None
        coll_obj: Any = None
        if "cells" in arch_data and arch_data["cells"] is not None:
            coll_name, coll_obj = "cells", arch_data["cells"]
        elif "elites" in arch_data and arch_data["elites"] is not None:
            coll_name, coll_obj = "elites", arch_data["elites"]

        if coll_name is not None:
            if not isinstance(coll_obj, (dict, list)):
                cov_errors.append(f"malformed archive {coll_name} collection")
            else:
                seen_keys: set[str] = set()
                seen_embedded: set[str] = set()
                seen_bd_cells: set[str] = set()
                had_embedded = False
                had_bd = False
                items_iter: List[Tuple[Optional[str], Any]] = (
                    [(str(k), v) for k, v in coll_obj.items()]
                    if isinstance(coll_obj, dict)
                    else [(None, v) for v in coll_obj]
                )
                for k_str, rec in items_iter:
                    if not isinstance(rec, dict):
                        cov_errors.append(f"malformed archive {coll_name} record")
                        break
                    if k_str is not None:
                        if eff_is_grid2d and grid_bins_val is not None:
                            if _parse_grid_key(k_str, grid_bins_val) is None:
                                cov_errors.append(f"invalid or out-of-bounds grid2d cell key '{_sanitize_str(k_str)[:32]}'")
                                break
                        elif mode == "cvt3d" and cvt_k_val is not None:
                            if not (k_str.startswith("cvt_") and k_str[4:].isascii() and k_str[4:].isdigit()):
                                cov_errors.append(f"invalid cvt3d cell key '{_sanitize_str(k_str)[:32]}'")
                                break
                            try:
                                ci = int(k_str[4:])
                            except (ValueError, OverflowError):
                                ci = -1
                            if ci < 0 or ci >= cvt_k_val or f"cvt_{ci}" != k_str:
                                cov_errors.append(f"out-of-bounds cvt3d cell key '{_sanitize_str(k_str)[:32]}'")
                                break
                        seen_keys.add(k_str)

                    emb_cell: Optional[str] = None
                    if "cell" in rec and rec["cell"] is not None:
                        had_embedded = True
                        if not isinstance(rec["cell"], str) or not rec["cell"].strip():
                            cov_errors.append("malformed embedded cell identifier")
                            break
                        emb_cell = rec["cell"]
                        if k_str is not None and emb_cell != k_str:
                            cov_errors.append(f"archive cell key '{_sanitize_str(k_str)[:32]}' disagrees with embedded cell '{_sanitize_str(emb_cell)[:32]}'")
                            break
                        if emb_cell in seen_embedded:
                            cov_errors.append(f"duplicate embedded cell '{_sanitize_str(emb_cell)[:32]}' in archive")
                            break
                        seen_embedded.add(emb_cell)

                    exp_cell: Optional[str] = None
                    if "bd" in rec and rec["bd"] is not None:
                        had_bd = True
                        bd_raw = rec["bd"]
                        if not isinstance(bd_raw, list) or len(bd_raw) < 2:
                            cov_errors.append("malformed archive elite bd vector")
                            break
                        parsed_rec_bd = [_strict_float(x) for x in bd_raw]
                        if any(x is None for x in parsed_rec_bd):
                            cov_errors.append("invalid archive elite bd coordinate")
                            break
                        b0, b1 = float(parsed_rec_bd[0]), float(parsed_rec_bd[1])  # type: ignore[arg-type]
                        if eff_is_grid2d and grid_bins_val is not None:
                            exp_cell = _grid_cell_from_bd(b0, b1, grid_bins_val)
                        elif mode == "cvt3d" and cvt_centroids and len(bd_raw) >= 3:
                            b2 = float(parsed_rec_bd[2])  # type: ignore[arg-type]
                            cx, cy, cz = min(1.0, max(0.0, b0)), min(1.0, max(0.0, b1)), min(1.0, max(0.0, b2))
                            best_i = min(
                                range(len(cvt_centroids)),
                                key=lambda idx: (cx - cvt_centroids[idx][0]) ** 2 + (cy - cvt_centroids[idx][1]) ** 2 + (cz - cvt_centroids[idx][2]) ** 2,
                            )
                            exp_cell = f"cvt_{best_i}"
                        if exp_cell is not None:
                            if k_str is not None and k_str != exp_cell:
                                cov_errors.append(f"archive cell key '{_sanitize_str(k_str)[:32]}' disagrees with bd-derived cell '{exp_cell}'")
                                break
                            if emb_cell is not None and emb_cell != exp_cell:
                                cov_errors.append(f"embedded cell '{_sanitize_str(emb_cell)[:32]}' disagrees with bd-derived cell '{exp_cell}'")
                                break
                            if exp_cell in seen_bd_cells:
                                cov_errors.append(f"duplicate bd-derived cell '{exp_cell}' in archive")
                                break
                            seen_bd_cells.add(exp_cell)

                    if "genome" in rec and rec["genome"] is not None:
                        if not isinstance(rec["genome"], list) or len(rec["genome"]) == 0 or any(_strict_float(x) is None for x in rec["genome"]):
                            cov_errors.append("invalid archive elite genome")
                            break
                    if "fitness" in rec and rec["fitness"] is not None and _strict_float(rec["fitness"]) is None:
                        cov_errors.append("invalid archive elite fitness")
                        break

                    if any(pk in rec and rec[pk] is not None for pk in ("bd", "genome", "fitness")):
                        cid = k_str or emb_cell or exp_cell
                        if cid is not None:
                            archive_producer_cells[cid] = rec

                if had_bd and seen_bd_cells:
                    raw_filled = len(seen_bd_cells)
                elif had_embedded and seen_embedded:
                    raw_filled = len(seen_embedded)
                elif isinstance(coll_obj, dict):
                    raw_filled = len(seen_keys)
                else:
                    raw_filled = len(coll_obj)

        decl_filled: Optional[int] = None
        for fkey in ("filled", "occupied_cells", "occupied"):
            if fkey in m_blk and m_blk[fkey] is not None:
                fv = _strict_int(m_blk[fkey])
                if fv is None or fv < 0:
                    cov_errors.append(f"invalid or negative {fkey}")
                else:
                    decl_filled = fv
                break

        if raw_filled is not None and decl_filled is not None and raw_filled != decl_filled:
            cov_errors.append(f"declared filled ({_fmt_int_safe(decl_filled)}) disagrees with distinct archive cells ({_fmt_int_safe(raw_filled)})")

        eff_filled = raw_filled if raw_filled is not None else decl_filled
        eff_cap = decl_cap if decl_cap is not None else struct_cap
        derived_cov: Optional[float] = None
        if eff_filled is not None and eff_cap is not None:
            if eff_filled > eff_cap:
                cov_errors.append(f"occupied cells ({_fmt_int_safe(eff_filled)}) exceeds capacity ({_fmt_int_safe(eff_cap)})")
            else:
                derived_cov = _safe_int_ratio(eff_filled, eff_cap)

        decl_cov: Optional[float] = None
        if "coverage" in m_blk and m_blk["coverage"] is not None:
            cv = _strict_float(m_blk["coverage"])
            if cv is None or cv < 0.0 or cv > 1.0:
                cov_errors.append("coverage outside [0, 1] or non-numeric")
            else:
                decl_cov = cv

        if decl_cov is not None and derived_cov is not None:
            if abs(decl_cov - derived_cov) > 1e-4:
                cov_errors.append(
                    f"declared coverage ({decl_cov:.6f}) contradicts filled/capacity ({_fmt_int_safe(eff_filled)}/{_fmt_int_safe(eff_cap)}={derived_cov:.6f})"  # type: ignore[arg-type]
                )
            cov_raw = min(decl_cov, derived_cov)
        elif derived_cov is not None:
            cov_raw = derived_cov
        elif decl_cov is not None:
            cov_raw = decl_cov

        if "qd_score" in m_blk and m_blk["qd_score"] is not None:
            qv = _strict_float(m_blk["qd_score"])
            if qv is not None:
                qd_score = round(qv, 4)

    coverage_disp = round(cov_raw, 4) if cov_raw is not None else None
    min_cov_gate = float(gates_cfg["audit_d_min_coverage"])
    if cov_errors:
        cov_passed: Optional[bool] = False
    elif cov_raw is not None:
        cov_passed = cov_raw >= min_cov_gate
    else:
        cov_passed = None

    def _derive_cell_for_bd(bd_vec: Sequence[float]) -> Optional[str]:
        if eff_is_grid2d and grid_bins_val is not None and len(bd_vec) >= 2:
            return _grid_cell_from_bd(bd_vec[0], bd_vec[1], grid_bins_val)
        if mode == "cvt3d" and cvt_centroids and len(bd_vec) >= 3:
            cx, cy, cz = min(1.0, max(0.0, bd_vec[0])), min(1.0, max(0.0, bd_vec[1])), min(1.0, max(0.0, bd_vec[2]))
            best_i = min(
                range(len(cvt_centroids)),
                key=lambda idx: (cx - cvt_centroids[idx][0]) ** 2 + (cy - cvt_centroids[idx][1]) ** 2 + (cz - cvt_centroids[idx][2]) ** 2,
            )
            return f"cvt_{best_i}"
        return None

    sep_raw: Optional[float] = None
    sep_errors: List[str] = []
    n_arch: Optional[int] = None
    role_count: Optional[int] = None
    arch_errors: List[str] = []
    arch_notes: List[str] = []
    min_sep_gate = float(gates_cfg["audit_d_min_bd_separation"])

    if arches_data is not None:
        if "min_pairwise_bd_distance" in arches_data and arches_data["min_pairwise_bd_distance"] is not None:
            sv = _strict_float(arches_data["min_pairwise_bd_distance"])
            if sv is None or sv < 0.0:
                sep_errors.append("invalid or negative min_pairwise_bd_distance")
            else:
                sep_raw = sv
        pw_map: Optional[Dict[str, float]] = None
        if "pairwise_bd_distances" in arches_data and arches_data["pairwise_bd_distances"] is not None:
            pw = arches_data["pairwise_bd_distances"]
            if not isinstance(pw, dict) or len(pw) == 0:
                sep_errors.append("malformed pairwise_bd_distances")
            else:
                parsed_pw: Dict[str, float] = {}
                for pk, pv in pw.items():
                    pf = _strict_float(pv)
                    if pf is None or pf < 0.0:
                        sep_errors.append("invalid or negative pairwise_bd_distances entry")
                        parsed_pw = {}
                        break
                    parsed_pw[str(pk)] = pf
                if parsed_pw:
                    pw_map = parsed_pw
                    pw_min = min(parsed_pw.values())
                    if sep_raw is not None and abs(sep_raw - pw_min) > 1e-4:
                        sep_errors.append(f"min_pairwise_bd_distance ({sep_raw:.6f}) contradicts pairwise_bd_distances min ({pw_min:.6f})")
                    elif sep_raw is None:
                        sep_raw = pw_min
                    else:
                        sep_raw = min(sep_raw, pw_min)

        if "archetypes" in arches_data and arches_data["archetypes"] is not None:
            if isinstance(arches_data["archetypes"], dict):
                arch_map = arches_data["archetypes"]
                role_count = len(arch_map)
                producer_rec_keys = ("cell", "bd", "genome", "fitness", "eval_id")
                is_producer_arches = (
                    any(isinstance(av, dict) and any(pk in av for pk in producer_rec_keys) for av in arch_map.values())
                    or ("selection_method" in arches_data and arches_data["selection_method"] is not None)
                    or ("unconstrained_quadrant_backup" in arches_data and arches_data["unconstrained_quadrant_backup"] is not None)
                )

                # Scan ALL archetype descriptors without breaking early when one is omitted!
                bd_by_name: Dict[str, Tuple[float, float]] = {}
                missing_bd_names: List[str] = []
                for aname, av in arch_map.items():
                    sname = str(aname)
                    if not isinstance(av, dict):
                        sep_errors.append(f"malformed archetype record '{_sanitize_str(sname)[:32]}'")
                        arch_errors.append(f"malformed archetype record '{_sanitize_str(sname)[:32]}'")
                        continue
                    if "bd" not in av or av["bd"] is None:
                        missing_bd_names.append(sname)
                        continue
                    if not isinstance(av["bd"], list) or len(av["bd"]) < 2:
                        sep_errors.append(f"malformed archetype bd on '{_sanitize_str(sname)[:32]}'")
                        continue
                    parsed_bd = [_strict_float(x) for x in av["bd"]]
                    if any(x is None for x in parsed_bd):
                        sep_errors.append(f"invalid archetype bd coordinate on '{_sanitize_str(sname)[:32]}'")
                        continue
                    if any(float(x) < -1e-9 or float(x) > 1.0 + 1e-9 for x in parsed_bd if x is not None):
                        sep_errors.append(f"archetype bd outside [0, 1] on '{_sanitize_str(sname)[:32]}'")
                        continue
                    bd_by_name[sname] = (float(parsed_bd[0]), float(parsed_bd[1]))  # type: ignore[arg-type]

                # Evaluate ALL available 2D pairs even when some descriptors are omitted!
                if len(bd_by_name) >= 2:
                    anames = list(bd_by_name.keys())
                    known_d2_min = min(
                        math.hypot(bd_by_name[anames[i]][0] - bd_by_name[anames[j]][0], bd_by_name[anames[i]][1] - bd_by_name[anames[j]][1])
                        for i in range(len(anames))
                        for j in range(i + 1, len(anames))
                    )
                    if pw_map is not None:
                        for pk, pv in pw_map.items():
                            if "__" in pk:
                                a_k, b_k = pk.split("__", 1)
                                if a_k in bd_by_name and b_k in bd_by_name:
                                    exp_d2 = math.hypot(bd_by_name[a_k][0] - bd_by_name[b_k][0], bd_by_name[a_k][1] - bd_by_name[b_k][1])
                                    if abs(pv - exp_d2) > 1e-4:
                                        sep_errors.append(
                                            f"pairwise_bd_distances[{_sanitize_str(pk)[:48]}] ({pv:.6f}) contradicts 2D archetype BD distance ({exp_d2:.6f})"
                                        )
                                        break
                    if not missing_bd_names:
                        if sep_raw is not None and abs(sep_raw - known_d2_min) > 1e-4:
                            sep_errors.append(
                                f"min_pairwise_bd_distance ({sep_raw:.6f}) contradicts producer 2D archetype BD min ({known_d2_min:.6f})"
                            )
                        elif sep_raw is not None:
                            sep_raw = min(sep_raw, known_d2_min)
                        else:
                            sep_raw = known_d2_min
                    else:
                        if sep_raw is not None and sep_raw > known_d2_min + 1e-4:
                            sep_errors.append(
                                f"min_pairwise_bd_distance ({sep_raw:.6f}) exceeds known 2D pair minimum ({known_d2_min:.6f})"
                            )
                        if known_d2_min < min_sep_gate:
                            sep_errors.append(
                                f"known 2D archetype pair minimum ({known_d2_min:.6f}) below gate ({min_sep_gate})"
                            )
                        sep_raw = min(sep_raw, known_d2_min) if sep_raw is not None else known_d2_min

                if is_producer_arches and missing_bd_names:
                    sep_errors.append(
                        f"missing producer bd descriptor on archetype(s): {', '.join(_sanitize_str(x)[:24] for x in missing_bd_names)}"
                    )

                # Count distinct selected elite identities in producer format (keep role_assignments separate).
                if not is_producer_arches:
                    n_arch = role_count
                else:
                    distinct_counts: List[int] = []
                    any_cell_key = any(isinstance(av, dict) and "cell" in av for av in arch_map.values())
                    if any_cell_key:
                        cells_seen: set[str] = set()
                        for aname, av in arch_map.items():
                            if not isinstance(av, dict) or not isinstance(av.get("cell"), str) or not av["cell"].strip():
                                arch_errors.append(f"missing or invalid cell on producer archetype '{_sanitize_str(str(aname))[:24]}'")
                                break
                            cells_seen.add(av["cell"])
                        if not arch_errors:
                            distinct_counts.append(len(cells_seen))

                    any_eval_id = any(isinstance(av, dict) and av.get("eval_id") is not None for av in arch_map.values())
                    if any_eval_id:
                        eids_seen: set[int] = set()
                        for aname, av in arch_map.items():
                            eid = _strict_int(av.get("eval_id")) if isinstance(av, dict) else None
                            if eid is None or eid < 0:
                                arch_errors.append(f"missing or invalid eval_id on producer archetype '{_sanitize_str(str(aname))[:24]}'")
                                break
                            eids_seen.add(eid)
                        if eids_seen and not arch_errors:
                            distinct_counts.append(len(eids_seen))

                    any_genome = any(isinstance(av, dict) and av.get("genome") is not None for av in arch_map.values())
                    if any_genome:
                        genomes_seen: set[Tuple[float, ...]] = set()
                        for aname, av in arch_map.items():
                            gv = av.get("genome") if isinstance(av, dict) else None
                            if not isinstance(gv, list) or len(gv) == 0 or any(_strict_float(x) is None for x in gv):
                                arch_errors.append(f"missing or invalid genome on producer archetype '{_sanitize_str(str(aname))[:24]}'")
                                break
                            genomes_seen.add(tuple(round(float(_strict_float(x)), 9) for x in gv))  # type: ignore[arg-type]
                        if genomes_seen and not arch_errors:
                            distinct_counts.append(len(genomes_seen))

                    if len(bd_by_name) == role_count and role_count > 0:
                        distinct_counts.append(len({(round(v[0], 12), round(v[1], 12)) for v in bd_by_name.values()}))

                    n_arch = min(distinct_counts) if distinct_counts else 0
                    if n_arch < role_count:
                        arch_notes.append(f"only {n_arch} distinct elite(s) across {role_count} role assignments")

                # Reconcile producer archetypes against archive checkpoint incumbents / evaluation provenance!
                if is_producer_arches and archive_producer_cells:
                    sel_method = arches_data.get("selection_method")
                    if "selection_method" in arches_data and sel_method is not None and not isinstance(sel_method, str):
                        msg = "invalid non-string selection_method"
                        sep_errors.append(msg)
                        arch_errors.append(msg)
                    else:
                        def _matches_archive_incumbent(av_rec: Dict[str, Any]) -> bool:
                            if isinstance(av_rec.get("cell"), str) and av_rec["cell"] in archive_producer_cells:
                                return _elite_rec_matches(av_rec, archive_producer_cells[av_rec["cell"]])
                            if "cell" not in av_rec and isinstance(av_rec.get("bd"), list) and len(av_rec["bd"]) >= 2:
                                parsed = [_strict_float(x) for x in av_rec["bd"]]
                                if all(x is not None for x in parsed):
                                    dc = _derive_cell_for_bd([float(x) for x in parsed if x is not None])
                                    if dc is not None and dc in archive_producer_cells:
                                        return _elite_rec_matches(av_rec, archive_producer_cells[dc])
                            return False

                        all_match_incumbents = (
                            len(arch_map) > 0
                            and all(isinstance(av, dict) and _matches_archive_incumbent(av) for av in arch_map.values())
                        )

                        if sel_method is None:
                            if not all_match_incumbents:
                                msg = "archetypes out of sync with archive checkpoint incumbents"
                                sep_errors.append(msg)
                                arch_errors.append(msg)
                            elif set(arch_map.keys()) == {q[0] for q in _PRODUCER_QUADRANT_ARCHETYPES}:
                                exp_quads = _recompute_quadrant_archetypes(archive_producer_cells)
                                if exp_quads is not None:
                                    for rname, exp_rec in exp_quads.items():
                                        cur_rec = arch_map[rname]
                                        if cur_rec.get("cell") != exp_rec["cell"] or not _elite_rec_matches(cur_rec, exp_rec):
                                            msg = f"archetype '{rname}' disagrees with extract_quadrant_archetypes on current archive"
                                            sep_errors.append(msg)
                                            arch_errors.append(msg)
                                            break
                        elif sel_method == "domain_consistent_map_elites_from_48_real_evals":
                            if all_evals_data is not None:
                                evals_by_id: Dict[int, Dict[str, Any]] = {}
                                best_by_cell: Dict[str, Dict[str, Any]] = {}
                                eval_prov_err: Optional[str] = None
                                if len(all_evals_data) == 0:
                                    eval_prov_err = "empty all_evaluations provenance array"
                                elif decl_total_evals is not None and len(all_evals_data) != decl_total_evals:
                                    eval_prov_err = f"all_evaluations count ({len(all_evals_data)}) disagrees with archive total_evaluations ({decl_total_evals})"
                                else:
                                    for ev_item in all_evals_data:
                                        if not isinstance(ev_item, dict):
                                            eval_prov_err = "malformed record in all_evaluations"
                                            break
                                        eid = _strict_int(ev_item.get("eval_id"))
                                        efit = _strict_float(ev_item.get("fitness"))
                                        ebd = ev_item.get("bd")
                                        egen = ev_item.get("genome")
                                        if eid is None or efit is None or not isinstance(ebd, list) or len(ebd) < 2 or not isinstance(egen, list) or len(egen) == 0:
                                            eval_prov_err = "incomplete record in all_evaluations"
                                            break
                                        p_ebd = [_strict_float(x) for x in ebd]
                                        if any(x is None for x in p_ebd) or eid in evals_by_id:
                                            eval_prov_err = "invalid or duplicate record in all_evaluations"
                                            break
                                        evals_by_id[eid] = ev_item
                                        dcell = _derive_cell_for_bd([float(x) for x in p_ebd if x is not None])
                                        if dcell is not None:
                                            prev_b = best_by_cell.get(dcell)
                                            if prev_b is None or efit > float(_strict_float(prev_b["fitness"])):  # type: ignore[arg-type]
                                                best_by_cell[dcell] = ev_item
                                if eval_prov_err is None and best_by_cell:
                                    if set(best_by_cell.keys()) != set(archive_producer_cells.keys()) or any(
                                        not _elite_rec_matches(archive_producer_cells[ck], best_by_cell[ck]) for ck in best_by_cell
                                    ):
                                        eval_prov_err = "archive checkpoint incumbents disagree with all_evaluations max-fitness cells"
                                if eval_prov_err is None:
                                    uqb = arches_data.get("unconstrained_quadrant_backup")
                                    exp_quads = _recompute_quadrant_archetypes(archive_producer_cells)
                                    if not isinstance(uqb, dict) or not isinstance(uqb.get("archetypes"), dict):
                                        eval_prov_err = "missing unconstrained_quadrant_backup for domain-selected archetypes"
                                    else:
                                        uqb_map = uqb["archetypes"]
                                        if exp_quads is not None and (
                                            set(uqb_map.keys()) != set(exp_quads.keys())
                                            or any(
                                                not isinstance(uqb_map[rk], dict)
                                                or uqb_map[rk].get("cell") != exp_quads[rk]["cell"]
                                                or not _elite_rec_matches(uqb_map[rk], exp_quads[rk])
                                                for rk in exp_quads
                                            )
                                        ):
                                            eval_prov_err = "unconstrained_quadrant_backup disagrees with current archive checkpoint"
                                if eval_prov_err is None:
                                    for rname, av in arch_map.items():
                                        eid = _strict_int(av.get("eval_id")) if isinstance(av, dict) else None
                                        if eid is None or eid not in evals_by_id or not _elite_rec_matches(av, evals_by_id[eid]):
                                            eval_prov_err = f"domain-selected archetype '{_sanitize_str(str(rname))[:24]}' does not match all_evaluations"
                                            break
                                        src_ev = evals_by_id[eid]
                                        dcell = _derive_cell_for_bd([float(_strict_float(x)) for x in src_ev["bd"]])  # type: ignore[arg-type]
                                        if dcell is not None and av.get("cell") != dcell:
                                            eval_prov_err = f"domain-selected archetype '{_sanitize_str(str(rname))[:24]}' cell disagrees with evaluation bd"
                                            break
                                if eval_prov_err is not None:
                                    sep_errors.append(eval_prov_err)
                                    arch_errors.append(eval_prov_err)
                            else:
                                if not all_match_incumbents:
                                    msg = "archetypes out of sync with archive checkpoint incumbents (and no all_evaluations provenance)"
                                    sep_errors.append(msg)
                                    arch_errors.append(msg)
                                elif len(archive_producer_cells) > len({av.get("cell") for av in arch_map.values() if isinstance(av, dict)}):
                                    exp_quads = _recompute_quadrant_archetypes(archive_producer_cells)
                                    if exp_quads is not None and set(arch_map.keys()) == set(exp_quads.keys()):
                                        if any(arch_map[rk].get("cell") != exp_quads[rk]["cell"] or not _elite_rec_matches(arch_map[rk], exp_quads[rk]) for rk in exp_quads):
                                            msg = "archetypes out of sync with expanded archive checkpoint"
                                            sep_errors.append(msg)
                                            arch_errors.append(msg)
                        else:
                            if not all_match_incumbents:
                                msg = "archetypes out of sync with archive checkpoint incumbents"
                                sep_errors.append(msg)
                                arch_errors.append(msg)
            else:
                arch_errors.append("malformed archetypes map")

    min_sep_disp = round(sep_raw, 4) if sep_raw is not None else None
    if sep_errors:
        sep_passed: Optional[bool] = False
    elif sep_raw is not None:
        sep_passed = sep_raw >= min_sep_gate
    else:
        sep_passed = None

    if arch_errors:
        arch_passed: Optional[bool] = False
    elif n_arch is not None:
        arch_passed = n_arch >= 4
    else:
        arch_passed = None

    val_max_drift = None
    if val_data is not None and isinstance(val_data.get("archetypes"), dict):
        drifts = [
            dv for v in val_data["archetypes"].values()
            if isinstance(v, dict)
            for dv in [_strict_float(v.get("bd_drift_2d", 0.0))]
            if dv is not None
        ]
        if drifts:
            val_max_drift = round(max(drifts), 4)

    def _dedup_join(items: Sequence[str]) -> str:
        seen: List[str] = []
        for it in items:
            if it and it not in seen:
                seen.append(it)
        return "; ".join(seen)

    gates = [
        _gate("AuditD_coverage", name, "coverage", coverage_disp, f">= {gates_cfg['audit_d_min_coverage']}", cov_passed, _dedup_join(cov_errors)),
        _gate("AuditD_bd_separation", name, "min_pairwise_bd_distance", min_sep_disp, f">= {gates_cfg['audit_d_min_bd_separation']}", sep_passed, _dedup_join(sep_errors)),
        _gate("AuditD_archetypes", name, "distinct_archetypes", n_arch, ">= 4", arch_passed, _dedup_join(arch_errors + arch_notes)),
    ]
    summary = {
        "coverage": coverage_disp,
        "qd_score": qd_score,
        "min_pairwise_bd_distance": min_sep_disp,
        "distinct_archetypes": n_arch,
        "role_assignments": role_count,
        "heldout_max_bd_drift_2d": val_max_drift,
    }
    return {"dimension": name, "status": _rollup_status(gates), "metrics": summary, "gates": gates}
