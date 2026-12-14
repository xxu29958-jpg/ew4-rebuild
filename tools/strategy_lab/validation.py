"""Evidence parsing and verdicts. Thresholds and metric units belong to the caller."""
from __future__ import annotations

import math
import statistics
from typing import Any, Dict, Optional, Sequence, Tuple


def fmt_int_safe(val: int) -> str:
    """Format integers safely without hitting Python's 4,300-digit str() conversion cap."""
    if val.bit_length() > 200:
        return f"<int:{val.bit_length()}b>"
    return str(val)


def safe_str_val(val: Any, limit: int = 64) -> str:
    """Safely stringify arbitrary values without overflowing int-to-str conversion."""
    if isinstance(val, int) and not isinstance(val, bool) and val.bit_length() > 200:
        return f"<int:{val.bit_length()}b>"
    return sanitize_str(str(val))[:limit]


def safe_int_ratio(num: int, den: int) -> Optional[float]:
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


def sanitize_str(text: str) -> str:
    """Escape lone UTF-16 surrogates so UTF-8 JSON/Markdown writes never crash."""
    if all(not (0xD800 <= ord(ch) <= 0xDFFF) for ch in text):
        return text
    return "".join(f"\\u{ord(ch):04x}" if (0xD800 <= ord(ch) <= 0xDFFF) else ch for ch in text)


def sanitize_json_value(obj: Any) -> Any:
    """Recursively sanitize values for strict RFC 8259 JSON and valid UTF-8 output."""
    if obj is None or isinstance(obj, bool):
        return obj
    if isinstance(obj, str):
        return sanitize_str(obj)
    if isinstance(obj, int):
        if obj.bit_length() > 200:
            return f"<int:{obj.bit_length()}b>"
        return obj
    if isinstance(obj, float):
        if math.isfinite(obj):
            return obj
        return f"non-finite:{obj}"
    if isinstance(obj, dict):
        return {sanitize_str(str(k)): sanitize_json_value(v) for k, v in obj.items()}
    if isinstance(obj, (list, tuple)):
        return [sanitize_json_value(item) for item in obj]
    return sanitize_str(str(obj))


def raw_mean_or_none(vals: Sequence[Optional[float]]) -> Optional[float]:
    clean = [float(v) for v in vals if v is not None and math.isfinite(float(v))]
    return float(statistics.mean(clean)) if clean else None


def raw_median_or_none(vals: Sequence[Optional[float]]) -> Optional[float]:
    clean = [float(v) for v in vals if v is not None and math.isfinite(float(v))]
    return float(statistics.median(clean)) if clean else None


def mean_or_none(vals: Sequence[Optional[float]]) -> Optional[float]:
    raw = raw_mean_or_none(vals)
    return round(raw, 4) if raw is not None else None


def median_or_none(vals: Sequence[Optional[float]]) -> Optional[float]:
    raw = raw_median_or_none(vals)
    return round(raw, 4) if raw is not None else None


def parse_metric_num(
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
                iv = strict_int(raw_v)
                if iv is None:
                    return "INVALID", safe_str_val(raw_v), f"non-integer {k}"
                if (lo is not None and iv < lo) or (hi is not None and iv > hi):
                    return "INVALID", fmt_int_safe(iv) if iv.bit_length() > 200 else iv, f"{k} outside valid domain"
                return "OK", iv, ""
            fv = strict_float(raw_v)
            if fv is None:
                return "INVALID", safe_str_val(raw_v), f"non-numeric or non-finite {k}"
            if (lo is not None and fv < lo - 1e-12) or (hi is not None and fv > hi + 1e-12):
                return "INVALID", round(fv, 6), f"{k} outside valid domain"
            if lo is not None and fv < lo:
                fv = lo
            if hi is not None and fv > hi:
                fv = hi
            return "OK", fv, ""
    return "MISSING", None, ""


def num_gate(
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
        return gate(gate_id, dimension, metric, raw_val, threshold_str, False, note)
    if st == "MISSING" or raw_val is None:
        return gate(gate_id, dimension, metric, None, threshold_str, None, detail)
    disp = disp_override if disp_override is not None else (round(raw_val, 4) if isinstance(raw_val, float) else raw_val)
    return gate(gate_id, dimension, metric, disp, threshold_str, bool(cmp_fn(raw_val)), detail)


def gate(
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


def rollup_status(gates: Sequence[Dict[str, Any]]) -> str:
    counts = gate_counts(gates)
    if counts["total"] == counts["pending"]:
        return "PENDING"
    if counts["fail"]:
        return "FAIL"
    if counts["pending"]:
        return "PARTIAL_PASS"
    return "PASS"


def strict_int(val: Any) -> Optional[int]:
    if isinstance(val, bool) or val is None:
        return None
    if isinstance(val, int):
        return val
    return None


def strict_float(val: Any) -> Optional[float]:
    if isinstance(val, bool) or val is None:
        return None
    if isinstance(val, (int, float)):
        try:
            f = float(val)
        except (TypeError, ValueError, OverflowError):
            return None
        return f if math.isfinite(f) else None
    return None


def gate_counts(gates):
    """Count outcomes before any rounding for display."""
    if any(g.get("status") not in ("PASS", "FAIL", "PENDING") for g in gates):
        raise ValueError("unrecognized evidence status")
    return {
        "total": len(gates),
        "pass": sum(1 for g in gates if g["status"] == "PASS"),
        "fail": sum(1 for g in gates if g["status"] == "FAIL"),
        "pending": sum(1 for g in gates if g["status"] == "PENDING"),
    }
