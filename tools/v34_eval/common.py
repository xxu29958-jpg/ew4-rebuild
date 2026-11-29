"""Shared gates, JSON/numeric sanitizers, path resolvers, and observation loaders for V3.4 eval."""
from __future__ import annotations

import builtins
import contextlib
import csv
import hashlib
import io
import json
import math
import os
from pathlib import Path
import re
import statistics
import sys
from typing import Any, Dict, List, Optional, Sequence, Tuple, Union


DEFAULT_REPO_TOOLS = Path(
    r"C:\Users\Xy172\Documents\Codex\2026-11-10\4-c-v0-1-owner-2026-2\outputs\ew4-rebuild\tools"
)

# Default V3.4 Research & Gameplay Gates (overridable via --gates-json)
DEFAULT_V34_GATES: Dict[str, Any] = {
    # Dim 1: Skill Trace
    "d1_min_ols_slope": 0.0,
    "d1_min_spearman_rho_tier_means": 0.80,
    "d1_min_top_vs_bottom_win_rate": 0.70,
    "d1_max_top_vs_bottom_p": 0.05,
    # Dim 2: Tactical Diversity
    "d2_min_tactical_entropy": 0.60,
    "d2_max_dead_tactic_rate": 0.15,
    "d2_min_appropriateness": 0.60,
    # Dim 3: Battle Tension / Drama
    "d3_min_mean_ludii_drama": 0.05,
    "d3_min_swing_volatility": 0.010,
    "d3_max_swing_volatility": 0.250,
    "d3_min_surge_territorial_coupling": 0.25,
    # Dim 4: War Pacing
    "d4_max_longest_no_city_loss": 15,
    "d4_max_all_belligerent_idle_ratio": 0.10,
    "d4_min_late_choke_ratio": 0.20,
    "d4_min_decisive_breakthrough_rate": 0.35,
    "d4_max_cityless_countries": 0,
    # Dim 5: Counterfactual Agency
    "d5_min_cdd_composite": 0.15,
    "d5_min_pareto_non_dominance_ratio": 0.50,
    "d5_max_no_brainer_rate": 0.15,
    # Dim 6: Counterplay & Mistake Recovery
    "d6_max_alpha_rank_pi": 0.45,
    "d6_min_alpha_rank_pi": 0.05,
    "d6_min_hodge_nti": 0.10,
    "d6_min_recovery_elasticity": 0.35,
    # Dim 7: Replayability
    "d7_min_focal_city_jaccard": 0.30,
    "d7_min_global_city_jaccard": 0.15,
    "d7_min_global_milestone_levenshtein": 0.35,
    "d7_min_doctrine_retention_ratio": 0.75,
    # Dim 8: Emergent Narrative
    "d8_min_causal_arc_continuity": 0.75,
    "d8_min_commander_career_arcs": 1,
    "d8_min_force_preserved_events": 1,
    "d8_min_diplomatic_consequence_rate": 0.40,
    "d8_min_veteran_regiment_lineages": 1,
    # Dim 9: Cognitive Load
    "d9_min_delegation_offload_ratio": 0.35,
    "d9_max_human_apt_median": 35.0,
    "d9_max_human_apt_p95": 60.0,
    "d9_min_hldr": 0.35,
    # Audit A: Fog-of-War
    "audit_a_max_leakage": 0,
    # Audit B: Symmetry
    "audit_b_max_abs_seat_bias": 0.05,
    # Audit C: Bayesian Calibration
    "audit_c_max_ece": 0.08,
    # Audit D: MAP-Elites QD Archive
    "audit_d_min_coverage": 0.50,
    "audit_d_min_bd_separation": 0.30,
}


def _import_world_endgame(repo_tools: Path):
    tools_dir = repo_tools.resolve()
    tools_str = str(tools_dir)
    if sys.path[:1] != [tools_str]:
        if tools_str in sys.path:
            sys.path.remove(tools_str)
        sys.path.insert(0, tools_str)
    existing = sys.modules.get("world_endgame")
    if existing is not None:
        ex_file = getattr(existing, "__file__", None)
        if not ex_file or Path(ex_file).resolve().parent != tools_dir:
            for mod_name in [
                k for k in list(sys.modules)
                if k == "world_endgame" or k == "endgame_core" or k.startswith("endgame_core.")
            ]:
                sys.modules.pop(mod_name, None)
    import world_endgame  # type: ignore
    return world_endgame


@contextlib.contextmanager
def _unrounded_we(we):
    """Run world_endgame aggregators without premature intermediate display round(x, k) calls.

    Preserves 1-argument builtins.round(x) for exact integer rank conversion in Wilcoxon tests.
    """
    had_prev = "round" in we.__dict__
    prev_round = we.__dict__.get("round")
    we.__dict__["round"] = lambda val, ndigits=None: builtins.round(val) if ndigits is None else float(val)
    try:
        yield we
    finally:
        if had_prev:
            we.__dict__["round"] = prev_round
        else:
            we.__dict__.pop("round", None)


def _round_display_floats(obj: Any, digits: int = 4) -> Any:
    """Format raw float trees to clean display precision after gate decisions are finalized."""
    if isinstance(obj, bool) or obj is None or isinstance(obj, int):
        return obj
    if isinstance(obj, float):
        return round(obj, digits) if math.isfinite(obj) else obj
    if isinstance(obj, dict):
        out: Dict[Any, Any] = {}
        for k, v in obj.items():
            ks = str(k)
            sub_digits = 6 if ("_p_" in ks or ks.endswith("_p") or "p_one_sided" in ks or "p_two_sided" in ks) else (
                3 if ks in ("mean_final_cities", "mean_doctrine_entropy_bits", "mean_focus_sector_entropy_bits", "mean_target_entropy_bits") else digits
            )
            out[k] = _round_display_floats(v, sub_digits)
        return out
    if isinstance(obj, list):
        return [_round_display_floats(v, digits) for v in obj]
    return obj


def _fmt_int_safe(val: int) -> str:
    """Format integers safely without hitting Python's 4,300-digit str() conversion cap."""
    if val.bit_length() > 200:
        return f"<int:{val.bit_length()}b>"
    return str(val)


def _safe_str_val(val: Any, limit: int = 64) -> str:
    """Safely stringify arbitrary values without overflowing int-to-str conversion."""
    if isinstance(val, int) and not isinstance(val, bool) and val.bit_length() > 200:
        return f"<int:{val.bit_length()}b>"
    return _sanitize_str(str(val))[:limit]


def _safe_int_ratio(num: int, den: int) -> Optional[float]:
    """Compute num / den as finite float for arbitrary-precision ints without OverflowError."""
    if den <= 0:
        return None
    if num == 0:
        return 0.0
    if num.bit_length() <= 1000 and den.bit_length() <= 1000:
        try:
            r = num / den
            return r if math.isfinite(r) else None
        except OverflowError:
            pass
    diff_bits = num.bit_length() - den.bit_length()
    if diff_bits < -1080:
        return 0.0
    if diff_bits > 1020:
        return None
    shift = max(num.bit_length(), den.bit_length()) - 500
    if shift > 0:
        n_s = num >> shift
        d_s = den >> shift
        if d_s <= 0:
            return None
        r = n_s / d_s
        return r if math.isfinite(r) else None
    return None


def _sanitize_str(text: str) -> str:
    """Escape lone UTF-16 surrogates so UTF-8 JSON/Markdown writes never crash."""
    if all(not (0xD800 <= ord(ch) <= 0xDFFF) for ch in text):
        return text
    return "".join(f"\\u{ord(ch):04x}" if (0xD800 <= ord(ch) <= 0xDFFF) else ch for ch in text)


def _sanitize_json_value(obj: Any) -> Any:
    """Recursively sanitize values for strict RFC 8259 JSON and valid UTF-8 output."""
    if obj is None or isinstance(obj, bool):
        return obj
    if isinstance(obj, str):
        return _sanitize_str(obj)
    if isinstance(obj, int):
        if obj.bit_length() > 200:
            return f"<int:{obj.bit_length()}b>"
        return obj
    if isinstance(obj, float):
        if math.isfinite(obj):
            return obj
        return f"non-finite:{obj}"
    if isinstance(obj, dict):
        return {_sanitize_str(str(k)): _sanitize_json_value(v) for k, v in obj.items()}
    if isinstance(obj, (list, tuple)):
        return [_sanitize_json_value(item) for item in obj]
    return _sanitize_str(str(obj))


def _read_json_checked(path: Optional[Path]) -> Tuple[bool, Any, Optional[str]]:
    if path is None or not path.is_file():
        return False, None, None
    try:
        obj = json.loads(path.read_text(encoding="utf-8-sig"))
    except (OSError, UnicodeDecodeError, json.JSONDecodeError, ValueError) as exc:
        return True, None, _sanitize_str(f"json decode error: {exc}")
    return True, obj, None


def _read_json(path: Optional[Path]) -> Optional[Dict[str, Any]]:
    found, obj, err = _read_json_checked(path)
    if not found or err is not None or not isinstance(obj, dict):
        return None
    return obj


def _first_existing(
    root: Optional[Path],
    rel_candidates: Sequence[str],
    *,
    exclude_dir: Optional[Path] = None,
) -> Optional[Path]:
    if root is None:
        return None
    for rel in rel_candidates:
        p = root / rel
        if p.exists() and not _is_excluded_output_tree(p, exclude_dir):
            return p
    return None


def _resolve_json_member_path(
    raw_p: Union[str, Path],
    json_path: Optional[Path] = None,
    research_root: Optional[Path] = None,
) -> Path:
    p = Path(raw_p)
    if p.is_absolute():
        return p
    bases: List[Path] = []
    if json_path is not None:
        jp_dir = json_path.resolve().parent if json_path.exists() else Path(os.path.abspath(str(json_path))).parent
        bases.append(jp_dir)
        if jp_dir.parent != jp_dir:
            bases.append(jp_dir.parent)
    if research_root is not None:
        rr_dir = research_root.resolve() if research_root.exists() else Path(os.path.abspath(str(research_root)))
        if rr_dir not in bases:
            bases.append(rr_dir)
    for base in bases:
        cand = base / p
        if cand.exists():
            return cand.resolve()
    if bases:
        return Path(os.path.abspath(str(bases[0] / p)))
    return Path(os.path.abspath(str(p)))


_CAMPAIGN_LEDGER_FILES = (
    "experiment.tsv",
    "rounds.tsv",
    "cities.tsv",
    "theater-metrics.tsv",
    "commands.tsv",
    "timing.tsv",
    "merit-ledger.tsv",
    "honors.tsv",
    "diplomacy-events.tsv",
    "unit-lineage.tsv",
    "country-turns.tsv",
    "isolated-forces.tsv",
    "endgame.json",
    "initial.ew4save",
    "final.ew4save",
    "steps.txt",
)

_REPORT_OUTPUT_FILENAMES = frozenset({
    "v34_9dim_gameplay_summary.json",
    "v34_9dim_gameplay_report.md",
})


def _is_observation_dir(path: Path) -> bool:
    return path.is_dir() and any((path / fn).is_file() for fn in _CAMPAIGN_LEDGER_FILES)


def _is_report_only_dir(d: Path) -> bool:
    if not d.is_dir() or _is_observation_dir(d):
        return False
    try:
        entries = list(d.iterdir())
    except OSError:
        return False
    return all(
        ch.is_file() and (ch.name in _REPORT_OUTPUT_FILENAMES or ch.name.startswith(".tmp_"))
        for ch in entries
    )


def _is_excluded_output_tree(p: Path, excl: Optional[Path]) -> bool:
    if excl is None or not p.is_dir() or _is_observation_dir(p):
        return False
    p_abs = Path(os.path.normcase(os.path.abspath(str(p))))
    e_abs = Path(os.path.normcase(os.path.abspath(str(excl))))
    if p_abs == e_abs:
        return _is_report_only_dir(p)
    try:
        e_abs.relative_to(p_abs)
    except ValueError:
        return False
    cur = p
    while True:
        cur_abs = Path(os.path.normcase(os.path.abspath(str(cur))))
        if cur_abs == e_abs:
            return _is_report_only_dir(cur)
        try:
            entries = list(cur.iterdir()) if cur.is_dir() else []
        except OSError:
            return False
        if not entries:
            return True
        if len(entries) != 1 or not entries[0].is_dir():
            return False
        nxt = entries[0]
        nxt_abs = Path(os.path.normcase(os.path.abspath(str(nxt))))
        try:
            e_abs.relative_to(nxt_abs)
        except ValueError:
            return False
        cur = nxt


def _discover_observation_dirs(root: Optional[Path], *, exclude_dir: Optional[Path] = None) -> List[Path]:
    if root is None or not root.is_dir():
        return []
    if _is_observation_dir(root):
        return [root]
    found = [
        p
        for p in sorted(root.iterdir())
        if not _is_excluded_output_tree(p, exclude_dir)
        and (
            _is_observation_dir(p)
            or (p.is_dir() and not p.name.startswith(".") and p.name != "__pycache__" and not any(p.iterdir()))
        )
    ]
    return found


def _raw_mean_or_none(vals: Sequence[Optional[float]]) -> Optional[float]:
    clean = [float(v) for v in vals if v is not None and math.isfinite(float(v))]
    return float(statistics.mean(clean)) if clean else None


def _raw_median_or_none(vals: Sequence[Optional[float]]) -> Optional[float]:
    clean = [float(v) for v in vals if v is not None and math.isfinite(float(v))]
    return float(statistics.median(clean)) if clean else None


def _mean_or_none(vals: Sequence[Optional[float]]) -> Optional[float]:
    raw = _raw_mean_or_none(vals)
    return round(raw, 4) if raw is not None else None


def _median_or_none(vals: Sequence[Optional[float]]) -> Optional[float]:
    raw = _raw_median_or_none(vals)
    return round(raw, 4) if raw is not None else None


def _parse_metric_num(
    src: Dict[str, Any],
    keys: Sequence[str],
    *,
    as_int: bool = False,
    lo: Optional[float] = None,
    hi: Optional[float] = None,
) -> Tuple[str, Any, str]:
    """Parse first non-None metric from src at full precision without rounding.

    Returns ('MISSING', None, ''), ('INVALID', bad_disp, reason), or ('OK', raw_val, '').
    """
    for k in keys:
        if k in src and src[k] is not None:
            raw_v = src[k]
            if as_int:
                iv = _strict_int(raw_v)
                if iv is None:
                    return "INVALID", _safe_str_val(raw_v), f"non-integer {k}"
                if (lo is not None and iv < lo) or (hi is not None and iv > hi):
                    return "INVALID", _fmt_int_safe(iv) if iv.bit_length() > 200 else iv, f"{k} outside valid domain"
                return "OK", iv, ""
            fv = _strict_float(raw_v)
            if fv is None:
                return "INVALID", _safe_str_val(raw_v), f"non-numeric or non-finite {k}"
            if (lo is not None and fv < lo - 1e-12) or (hi is not None and fv > hi + 1e-12):
                return "INVALID", round(fv, 6), f"{k} outside valid domain"
            if lo is not None and fv < lo:
                fv = lo
            if hi is not None and fv > hi:
                fv = hi
            return "OK", fv, ""
    return "MISSING", None, ""


def _num_gate(
    gate_id: str,
    dimension: str,
    metric: str,
    st: str,
    raw_val: Any,
    err: str,
    threshold_str: str,
    cmp_fn,
    detail: str = "",
    disp_override: Any = None,
) -> Dict[str, Any]:
    if st == "INVALID":
        note = "; ".join(x for x in (err, detail) if x)
        return _gate(gate_id, dimension, metric, raw_val, threshold_str, False, note)
    if st == "MISSING" or raw_val is None:
        return _gate(gate_id, dimension, metric, None, threshold_str, None, detail)
    disp = disp_override if disp_override is not None else (round(raw_val, 4) if isinstance(raw_val, float) else raw_val)
    return _gate(gate_id, dimension, metric, disp, threshold_str, bool(cmp_fn(raw_val)), detail)


def _gate(
    gate_id: str,
    dimension: str,
    metric: str,
    observed: Any,
    threshold_str: str,
    passed: Optional[bool],
    detail: str = "",
) -> Dict[str, Any]:
    if passed is None:
        status = "PENDING"
    elif passed:
        status = "PASS"
    else:
        status = "FAIL"
    return {
        "gate_id": gate_id,
        "dimension": dimension,
        "metric": metric,
        "observed": observed,
        "threshold": threshold_str,
        "status": status,
        "detail": detail,
    }


def _rollup_status(gates: Sequence[Dict[str, Any]]) -> str:
    statuses = [g["status"] for g in gates]
    if not statuses or all(s == "PENDING" for s in statuses):
        return "PENDING"
    if any(s == "FAIL" for s in statuses):
        return "FAIL"
    if any(s == "PENDING" for s in statuses):
        return "PARTIAL_PASS"
    return "PASS"


def _strict_int(val: Any) -> Optional[int]:
    if isinstance(val, bool) or val is None:
        return None
    if isinstance(val, int):
        return val
    return None


def _strict_float(val: Any) -> Optional[float]:
    if isinstance(val, bool) or val is None:
        return None
    if isinstance(val, (int, float)):
        try:
            f = float(val)
        except (TypeError, ValueError, OverflowError):
            return None
        return f if math.isfinite(f) else None
    return None


def _case_int(val: Any, default: Optional[int] = None) -> Optional[int]:
    if isinstance(val, bool) or val is None:
        return default
    if isinstance(val, int):
        return val
    if isinstance(val, str):
        s = val.strip()
        if s and (
            (s.isascii() and s.isdigit())
            or (len(s) > 1 and s[0] == "-" and s[1:].isascii() and s[1:].isdigit())
        ):
            try:
                return int(s)
            except (ValueError, OverflowError):
                return default
    return default


def _case_bool_flag(val: Any) -> Optional[bool]:
    if isinstance(val, bool):
        return val
    if isinstance(val, int):
        if val in (0, 1):
            return bool(val)
        return None
    if isinstance(val, str):
        s = val.strip().lower()
        if s in ("1", "true", "pass"):
            return True
        if s in ("0", "false", "fail"):
            return False
    return None


def _folder_campaign_identity_eval(we, folder: Path, requested_seat: Optional[int] = None) -> Dict[str, Any]:
    if hasattr(we, "_folder_campaign_identity"):
        from inspect import signature
        identity = we._folder_campaign_identity
        kwargs = {"requested_seat": requested_seat} if requested_seat is not None and "requested_seat" in signature(identity).parameters else {}
        out_id = dict(identity(folder, **kwargs))
        if "cohort_seed" in out_id:
            return out_id
        exp_path = folder / "experiment.tsv"
        if exp_path.is_file():
            exp_rows = list(we.records(exp_path))
            if exp_rows and exp_rows[0].get("seat") not in (None, ""):
                s_parsed = _case_int(exp_rows[0]["seat"])
                if s_parsed is None:
                    out_id.pop("exp_seat", None)
                else:
                    out_id["exp_seat"] = s_parsed
        return out_id
    out_id = {}
    exp_path = folder / "experiment.tsv"
    if exp_path.is_file():
        exp_rows = list(we.records(exp_path))
        if exp_rows:
            if exp_rows[0].get("seed") not in (None, ""):
                out_id["exp_seed"] = str(exp_rows[0]["seed"]).strip()
            if exp_rows[0].get("seat") not in (None, ""):
                s_parsed = _case_int(exp_rows[0]["seat"])
                if s_parsed is not None:
                    out_id["exp_seat"] = s_parsed
    if hasattr(we, "_infer_folder_seed_and_seat"):
        hint_seed, hint_seat = we._infer_folder_seed_and_seat(folder)
    else:
        m_s = re.search(
            r"(?:^|[_-])(?:seed[_-]?|s)(\d{3,6})(?:$|[_-])|^\d{2}-(\d{3,6})(?:$|[_-])",
            folder.name,
            re.IGNORECASE,
        )
        hint_seed = (m_s.group(1) or m_s.group(2)) if m_s else None
        hint_seat = None
    out_id["hint_seed"] = out_id.get("exp_seed") if out_id.get("exp_seed") is not None else hint_seed
    out_id["hint_seat"] = out_id.get("exp_seat") if out_id.get("exp_seat") is not None else hint_seat
    init_save = folder / "initial.ew4save"
    if init_save.is_file():
        out_id["initial_save_sha256"] = hashlib.sha256(init_save.read_bytes()).hexdigest()
    return out_id


def _exp_values_equal(va: Any, vb: Any, tol_f: float) -> bool:
    if isinstance(va, bool) or isinstance(vb, bool):
        return type(va) is type(vb) and va == vb
    if isinstance(va, (int, float)) and isinstance(vb, (int, float)):
        fa, fb = _strict_float(va), _strict_float(vb)
        if fa is None or fb is None:
            return False
        return abs(fa - fb) <= tol_f
    if isinstance(va, dict) and isinstance(vb, dict):
        if set(va.keys()) != set(vb.keys()):
            return False
        return all(_exp_values_equal(va[sk], vb[sk], tol_f) for sk in va)
    if isinstance(va, list) and isinstance(vb, list):
        if len(va) != len(vb):
            return False
        return all(_exp_values_equal(xa, xb, tol_f) for xa, xb in zip(va, vb))
    return va == vb


def _attach_ledger_flags(m: Dict[str, Any], d: Path, comp: Optional[Dict[str, bool]] = None) -> Dict[str, Any]:
    c = comp or {}
    m["_dir_name"], m["_dir_path"] = d.name, str(d)
    m["_has_cities_tsv"] = (d / "cities.tsv").is_file() and c.get("cities", True)
    m["_has_rounds_tsv"] = (d / "rounds.tsv").is_file() and c.get("snapshot", c.get("rounds", True)) and m.get("initial_cities") is not None
    m["_has_focal_rounds"] = (d / "rounds.tsv").is_file() and m.get("human_apt_median") is not None and m.get("human_apt_p95") is not None
    m["_has_timing_tsv"] = (d / "timing.tsv").is_file() and c.get("timing", True)
    m["_has_commands_tsv"] = (d / "commands.tsv").is_file() and (c.get("commands", True) or (c.get("archived_tactical_sample", False) and m.get("tactical_schema") is not None))
    m["_has_focal_commands"] = (d / "commands.tsv").is_file() and (c.get("focal_commands", False) or any(m.get(k) is not None for k in ("human_apt_median", "human_apt_p95", "high_leverage_decision_ratio")))
    m["_has_tm_tsv"] = (d / "theater-metrics.tsv").is_file() and c.get("tm", True)
    m["_has_merit_tsv"] = (d / "merit-ledger.tsv").is_file() and c.get("merit", True)
    m["_has_honors_tsv"] = (d / "honors.tsv").is_file() and c.get("honors", True)
    m["_has_dip_tsv"] = (d / "diplomacy-events.tsv").is_file() and c.get("dip", True)
    m["_has_lineage_tsv"] = (d / "unit-lineage.tsv").is_file() and c.get("lineage", True)
    return m


def _tsv_rows_fallback(path: Path) -> List[Dict[str, str]]:
    raw = path.read_bytes()
    if not raw.endswith((b"\n", b"\r")):
        raw = raw[:max(raw.rfind(b"\n"), raw.rfind(b"\r")) + 1]
    stream = io.StringIO(raw.decode("utf-8-sig"), newline="")
    return list(csv.DictReader(stream, delimiter="\t"))


def _norm_tsv_bytes_eval(p: Path) -> bytes:
    b = p.read_bytes()
    if b.startswith(b"\xef\xbb\xbf"):
        b = b[3:]
    b = b.replace(b"\r\n", b"\n").replace(b"\r", b"\n")
    header = b[:b.find(b"\n")]
    if header.endswith(b"\tfocal_seat\tcampaign_seed\tadvisor_seed\trecorded_scenario"):
        count = header.count(b"\t") - 3  # Exclude the four recording identity fields.
        return b"\n".join(b"\t".join(line.split(b"\t", count)[:count]) for line in b.split(b"\n"))
    return b


def _has_tsv_data_bytes_eval(norm_b: bytes) -> bool:
    nl = norm_b.find(b"\n")
    return nl >= 0 and bool(norm_b[nl + 1 :].strip())


def _tsv_relation_eval(p1: Path, p2: Path) -> str:
    try:
        b1 = _norm_tsv_bytes_eval(p1)
        b2 = _norm_tsv_bytes_eval(p2)
    except OSError:
        return "DISAGREE"
    if not _has_tsv_data_bytes_eval(b1) or not _has_tsv_data_bytes_eval(b2):
        return "EMPTY"
    if b1 == b2:
        return "EQUAL"
    if b1.startswith(b2) or b2.startswith(b1):
        return "PREFIX"
    try:
        r1 = _tsv_rows_fallback(p1)
        r2 = _tsv_rows_fallback(p2)
    except (OSError, ValueError, csv.Error):
        return "DISAGREE"
    t1 = b"" if b1.endswith(b"\n") else b1[b1.rfind(b"\n") + 1 :]
    t2 = b"" if b2.endswith(b"\n") else b2[b2.rfind(b"\n") + 1 :]
    if not t1 and not t2:
        if not r1 or not r2:
            return "EMPTY"
        if len(r1) == len(r2) and r1 == r2:
            return "EQUAL"
        return "PREFIX" if (r2[: len(r1)] == r1 if len(r1) <= len(r2) else r1[: len(r2)] == r2) else "DISAGREE"
    for sr, st, lr, lt, lb in ((r1, t1, r2, t2, b2), (r2, t2, r1, t1, b1)):
        if not st and sr and (len(sr) < len(lr) or (len(sr) == len(lr) and bool(lt))) and lr[: len(sr)] == sr:
            return "PREFIX"
        if st and len(sr) <= len(lr) and lr[: len(sr)] == sr and 1 + len(sr) < len(ll := lb.splitlines()) and ll[1 + len(sr)].startswith(st):
            return "PREFIX"
    return "DISAGREE"


def _same_campaign_observation_eval(we, d1: Path, d2: Path) -> bool:
    _ = we
    if os.path.normcase(os.path.abspath(str(d1))) == os.path.normcase(os.path.abspath(str(d2))):
        return True
    if not (d1.is_dir() and d2.is_dir()):
        return False
    f1_fin = d1 / "final.ew4save"
    f2_fin = d2 / "final.ew4save"
    is_synth_1 = f1_fin.is_file() and f1_fin.stat().st_size == 8 and f1_fin.read_bytes() == b"EW4SYNTH"
    is_synth_2 = f2_fin.is_file() and f2_fin.stat().st_size == 8 and f2_fin.read_bytes() == b"EW4SYNTH"
    r1_exp = _tsv_rows_fallback(d1 / "experiment.tsv") if (d1 / "experiment.tsv").is_file() else []
    r2_exp = _tsv_rows_fallback(d2 / "experiment.tsv") if (d2 / "experiment.tsv").is_file() else []
    if is_synth_1 and is_synth_2 and r1_exp and r2_exp:
        if (r1_exp[0].get("seed"), r1_exp[0].get("tuning")) != (r2_exp[0].get("seed"), r2_exp[0].get("tuning")):
            return False
    cfg_keys = ("scenario", "seat", "seed", "player_policy", "enemy_policy", "domination", "steady", "tuning")
    exp_same_cfg = (
        not (r1_exp and r2_exp)
        or tuple(r1_exp[0].get(k, "") for k in cfg_keys) == tuple(r2_exp[0].get(k, "") for k in cfg_keys)
    )
    if not (r1_exp and r2_exp):
        f1_init = d1 / "initial.ew4save"
        f2_init = d2 / "initial.ew4save"
        if f1_init.is_file() and f2_init.is_file():
            if hashlib.sha256(f1_init.read_bytes()).hexdigest() != hashlib.sha256(f2_init.read_bytes()).hexdigest():
                exp_same_cfg = False
    has_non_synth_fin = f1_fin.is_file() and f2_fin.is_file() and not (is_synth_1 and is_synth_2)
    fin_rel = "EMPTY"
    if has_non_synth_fin:
        b1_fin = f1_fin.read_bytes()
        b2_fin = f2_fin.read_bytes()
        if b1_fin and b2_fin:
            if b1_fin == b2_fin:
                fin_rel = "EQUAL"
            elif exp_same_cfg and (b1_fin.startswith(b2_fin) or b2_fin.startswith(b1_fin)):
                fin_rel = "PREFIX"
            else:
                return False
    prim_rels: Dict[str, str] = {}
    for fn in ("commands.tsv", "rounds.tsv"):
        p1, p2 = d1 / fn, d2 / fn
        if p1.is_file() and p2.is_file():
            rel = _tsv_relation_eval(p1, p2)
            prim_rels[fn] = rel
            if rel == "DISAGREE":
                return False
    aux_rels: Dict[str, str] = {}
    for fn in ("theater-metrics.tsv", "cities.tsv", "merit-ledger.tsv", "unit-lineage.tsv", "honors.tsv", "diplomacy-events.tsv"):
        p1, p2 = d1 / fn, d2 / fn
        if p1.is_file() and p2.is_file():
            rel = _tsv_relation_eval(p1, p2)
            aux_rels[fn] = rel
            if rel == "DISAGREE":
                return False
    if fin_rel == "EQUAL" or "EQUAL" in prim_rels.values():
        return True
    if is_synth_1 and is_synth_2:
        if "PREFIX" in prim_rels.values() and exp_same_cfg:
            return True
        if not (d1 / "commands.tsv").is_file() or not (d2 / "commands.tsv").is_file():
            return exp_same_cfg
        return False
    if exp_same_cfg:
        if fin_rel == "PREFIX" or "PREFIX" in prim_rels.values():
            return True
        if any(rel in ("EQUAL", "PREFIX") for rel in aux_rels.values()):
            return True
    return False


def _load_or_compute_runs(
    we,
    dirs: Sequence[Path],
    cache: Dict[Tuple[Path, Optional[int]], Dict[str, Any]],
    seat_override: Optional[int] = None,
    *,
    require_replayability_cohort: bool = False,
) -> Tuple[List[Dict[str, Any]], Optional[str]]:
    if not dirs:
        return [], None
    if seat_override is not None and int(seat_override) < 0:
        return [], f"invalid CLI --seat override {seat_override}"
    fids_coh = [_folder_campaign_identity_eval(we, d, seat_override) for d in dirs]
    for fid in fids_coh:
        if fid.get("sidecar_conflict"):
            return [], (None if require_replayability_cohort else str(fid["sidecar_conflict"]))
        if seat_override is not None:
            if fid.get("exp_seat") is not None and int(fid["exp_seat"]) != int(seat_override):
                return [], f"requested seat {seat_override} conflicts with campaign seat {fid['exp_seat']}"
            if fid.get("exp_seat") is None and fid.get("ledger_seat") is not None and int(fid["ledger_seat"]) != int(seat_override):
                return [], f"requested seat {seat_override} conflicts with telemetry focal seat {fid['ledger_seat']}"
    if len(dirs) >= 2:
        if any(
            (fid.get("exp_seed") is None and (require_replayability_cohort or not fid.get("seed_unknown", fid.get("exp_advisor_seed") is not None)))
            or (fid.get("exp_seat") is None and (require_replayability_cohort or seat_override is None))
            for fid in fids_coh
        ):
            return [], None
        coh_seats = [int(fid["hint_seat"]) for fid in fids_coh if fid.get("hint_seat") is not None]
        if require_replayability_cohort:
            cohort_seeds = {fid.get("cohort_seed", fid.get("hint_seed")) for fid in fids_coh}
            scenarios = {fid["scenario"] for fid in fids_coh if fid.get("scenario")}
            if None in cohort_seeds or len(cohort_seeds) != len(dirs) or len(set(coh_seats)) != 1 or len(scenarios) > 1:
                return [], None
            if seat_override is not None and coh_seats[0] != int(seat_override):
                return [], f"requested seat {seat_override} conflicts with campaign seat {coh_seats[0]}"
            seen_saves: set[str] = set()
            seen_r1docs: set[str] = set()
            for fid in fids_coh:
                sv_s = fid.get("initial_save_sha256")
                if isinstance(sv_s, str) and sv_s:
                    if sv_s in seen_saves:
                        return [], None
                    seen_saves.add(sv_s)
                r1_s = fid.get("r1doc_sig")
                if isinstance(r1_s, str) and r1_s:
                    if r1_s in seen_r1docs:
                        return [], None
                    seen_r1docs.add(r1_s)
        else:
            eff_lg_seats = [
                int(seat_override) if seat_override is not None else int(fid["hint_seat"])
                for fid in fids_coh
            ]
            first_lg_save_id: Dict[str, Tuple[int, Optional[str]]] = {}
            first_lg_r1_seed: Dict[Tuple[int, str], Optional[str]] = {}
            for idx_lg, fid in enumerate(fids_coh):
                eff_st = eff_lg_seats[idx_lg]
                seed_s = fid.get("hint_seed")
                sv_s = fid.get("initial_save_sha256")
                if isinstance(sv_s, str) and sv_s:
                    if sv_s in first_lg_save_id and first_lg_save_id[sv_s] != (eff_st, seed_s):
                        return [], "conflicting experiment.tsv identity across shared initial.ew4save"
                    first_lg_save_id[sv_s] = (eff_st, seed_s)
                else:
                    r1_s = fid.get("r1doc_sig")
                    if isinstance(r1_s, str) and r1_s:
                        pair_r1 = (eff_st, r1_s)
                        if pair_r1 in first_lg_r1_seed and first_lg_r1_seed[pair_r1] != seed_s:
                            return [], "conflicting experiment.tsv seed across shared Round-1 doctrine"
                        first_lg_r1_seed[pair_r1] = seed_s
            for idx_a in range(len(dirs)):
                for idx_b in range(idx_a + 1, len(dirs)):
                    if eff_lg_seats[idx_a] == eff_lg_seats[idx_b] and _same_campaign_observation_eval(we, dirs[idx_a], dirs[idx_b]):
                        return [], None
    staged: List[Tuple[Tuple[Path, Optional[int]], Dict[str, Any]]] = []
    with _unrounded_we(we):
        for d, fid_d in zip(dirs, fids_coh):
            key = (d.resolve(), seat_override)
            if key in cache:
                staged.append((key, cache[key]))
                continue
            has_any_data_ledger = any(
                (d / fn).is_file()
                for fn in (
                    "rounds.tsv",
                    "timing.tsv",
                    "cities.tsv",
                    "commands.tsv",
                    "theater-metrics.tsv",
                    "merit-ledger.tsv",
                    "honors.tsv",
                    "diplomacy-events.tsv",
                    "unit-lineage.tsv",
                )
            )
            if not has_any_data_ledger:
                return [], None
            if fid_d.get("sidecar_conflict"):
                return [], (None if require_replayability_cohort else str(fid_d["sidecar_conflict"]))
            if seat_override is None and not (d / "experiment.tsv").is_file():
                return [], None
            comp_d: Dict[str, bool] = {}
            cov_kw = {"_ledger_coverage": comp_d} if "_ledger_coverage" in __import__("inspect").signature(we.experience_metrics).parameters else {}
            try:
                m = _attach_ledger_flags(dict(we.experience_metrics(d, seat=seat_override, **cov_kw)), d, comp_d)
            except (OSError, ValueError, KeyError, TypeError) as exc:
                em_globs = getattr(we.experience_metrics, "__globals__", None)
                if "Incomplete final country snapshot" in str(exc) and isinstance(em_globs, dict) and "_verified_endgame_player_won" in em_globs:
                    orig_vepw = em_globs["_verified_endgame_player_won"]
                    try:
                        em_globs["_verified_endgame_player_won"] = lambda *_a, **_kw: None
                        m = _attach_ledger_flags(dict(we.experience_metrics(d, seat=seat_override, **cov_kw)), d, comp_d)
                        for wk in ("player_won", "eventual_winner_seat", "global_lead_changes_per_30r", "ludii_drama", "max_comeback_deficit"):
                            m[wk] = None
                    except (OSError, ValueError, KeyError, TypeError):
                        return [], None
                    finally:
                        em_globs["_verified_endgame_player_won"] = orig_vepw
                else:
                    return [], None
            staged.append((key, m))
    for key, m in staged:
        cache[key] = m
    return [m for _, m in staged], None


def _parse_declared_seeds_eval(raw_seeds: Any) -> Tuple[Optional[List[str]], Optional[str]]:
    if not isinstance(raw_seeds, list) or not raw_seeds:
        return None, "invalid or empty declared seeds list"
    out_s: List[str] = []
    for item in raw_seeds:
        if isinstance(item, bool) or item is None:
            return None, "invalid boolean or null item in declared seeds list"
        sv = str(item).strip()
        if not sv:
            return None, "empty item in declared seeds list"
        out_s.append(sv)
    if len(out_s) != len(set(out_s)):
        return None, "duplicate seeds in declared seeds list"
    return out_s, None
