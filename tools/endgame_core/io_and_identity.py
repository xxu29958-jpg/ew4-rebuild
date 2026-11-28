"""Core taxonomies, pure-Python statistics, TSV readers, and campaign identity helpers."""
from __future__ import annotations

import builtins
from collections import Counter
import csv
import hashlib
import io
import math
import os
from pathlib import Path
import re
import struct
import sys
from typing import Any, Dict, List, Optional, Sequence, Tuple, Union


_FACADE_MODULES: List[Any] = []


def _register_facade_module(mod: Any) -> None:
    if mod not in _FACADE_MODULES:
        _FACADE_MODULES.append(mod)


def _we_round(val: Any, ndigits: Optional[int] = None) -> Any:
    mod = sys.modules.get("world_endgame")
    if mod is not None and "round" in mod.__dict__:
        rfn = mod.__dict__["round"]
    else:
        rfn = builtins.round
        for fm in reversed(_FACADE_MODULES):
            if "round" in fm.__dict__:
                rfn = fm.__dict__["round"]
                break
    return rfn(val) if ndigits is None else rfn(val, ndigits)


round = _we_round

TACTICAL_CLASSES: Tuple[str, ...] = (
    "siege_breach",
    "encirclement_flank",
    "focus_fire",
    "amphibious_landing",
    "fortified_defense",
    "fighting_withdrawal",
    "recon_probe",
)
TACTICAL_CLASS_SET = set(TACTICAL_CLASSES)

LEGACY_COARSE_KINDS: Tuple[str, ...] = (
    "move",
    "attack",
    "card",
    "trade",
    "reform",
    "repair",
    "dispatch",
    "steady_attack",
)
LEGACY_COARSE_KIND_SET = set(LEGACY_COARSE_KINDS)

COMMAND_KIND_NORMALIZE: Dict[str, str] = {
    "1": "move",
    "move": "move",
    "3": "attack",
    "attack": "attack",
    "10": "steady_attack",
    "steady_attack": "steady_attack",
    "4": "card",
    "card": "card",
    "9": "commander",
    "commander": "commander",
    "11": "manufacture",
    "manufacture": "manufacture",
    "12": "dispatch",
    "dispatch": "dispatch",
    "13": "trade",
    "trade": "trade",
    "15": "reform",
    "reform": "reform",
    "17": "repair",
    "repair": "repair",
    "aid": "aid",
    "diplomacy": "diplomacy",
    "end": "end",
}

HIGH_LEVERAGE_KINDS = {
    "attack",
    "steady_attack",
    "card",
    "trade",
    "reform",
    "repair",
    "dispatch",
    "manufacture",
    "commander",
    "aid",
    "diplomacy",
}

ADVERSE_CONTEXT_TOKENS = {
    "adverse",
    "adverse_odds",
    "outnumbered",
    "low_hp",
    "low_strength",
    "threatened",
    "isolated",
    "encircled",
    "losing",
    "under_pressure",
    "pinned",
    "unfavored",
}

FORTIFIED_CONTEXT_TOKENS = {
    "fortified",
    "fortified_target",
    "fortress",
    "walled",
    "city_fort",
    "defense_bonus",
    "siege_target",
    "city",
    "stronghold",
    "entrenched",
}

EXPOSED_CONTEXT_TOKENS = {
    "exposed",
    "exposed_flank",
    "flanked",
    "surrounded",
    "multi_axis",
    "pinning",
    "cutoff",
    "vulnerable",
    "open_flank",
    "rear_threat",
}

HIGH_LEVERAGE_CONTEXT_TOKENS = (
    ADVERSE_CONTEXT_TOKENS
    | FORTIFIED_CONTEXT_TOKENS
    | EXPOSED_CONTEXT_TOKENS
    | {
        "capture",
        "city_capture",
        "siege",
        "flank",
        "frontline",
        "combat",
        "withdrawal",
        "diplomacy",
        "production",
        "high_leverage",
        "amphibious",
        "recon",
        "focus_fire",
        "objective",
    }
)

DEFAULT_R7_SEEDS_ROOT = Path(
    r"D:\Codex-EW4\20261110\v33-algo-excellence\r7-research\historical-dice-survival"
)
DEFAULT_R7_PRUSSIA_STALEMATE = Path(
    r"D:\Codex-EW4\20261110\v33-algo-excellence\r7-research\longgame-global-120r\06-1805-enhanced-enhanced"
)
DEFAULT_V2_PRUSSIA_LONGGAME = Path(
    r"D:\Codex-EW4\20261110\v33-algo-excellence\longgame-global-120r-v2\06-1805-enhanced-enhanced"
)


def _tsv_fieldnames(path: Union[Path, str]) -> Tuple[str, ...]:
    p = Path(path)
    raw = p.read_bytes()
    if not raw.endswith((b"\n", b"\r")) and b"\n" not in raw and b"\r" not in raw:
        return ()
    nl_pos = [idx for idx in (raw.find(b"\n"), raw.find(b"\r")) if idx >= 0]
    hdr_b = raw[: min(nl_pos) + 1] if nl_pos else raw
    reader = csv.DictReader(io.StringIO(hdr_b.decode("utf-8-sig"), newline=""), delimiter="\t")
    return tuple(reader.fieldnames or ())


def records(path: Union[Path, str]):
    p = Path(path)
    raw = p.read_bytes()
    ends_nl = raw.endswith((b"\n", b"\r"))
    if ends_nl:
        with p.open(encoding="utf-8-sig", newline="") as stream:
            reader = csv.DictReader(stream, delimiter="\t")
            if reader.fieldnames:
                yield from reader
        return
    last_nl = max(raw.rfind(b"\n"), raw.rfind(b"\r"))
    if last_nl < 0:
        return
    try:
        raw[last_nl + 1 :].decode("utf-8")
    except UnicodeDecodeError:
        raw = raw[: last_nl + 1]
        ends_nl = True
    reader = csv.DictReader(io.StringIO(raw.decode("utf-8-sig"), newline=""), delimiter="\t")
    fields = tuple(reader.fieldnames or ())
    if not fields:
        return
    if ends_nl:
        yield from reader
        return
    prev: Optional[Dict[Any, Any]] = None
    for row in reader:
        if prev is not None:
            yield prev
        prev = row
    if prev is not None:
        last_val = prev.get(fields[-1])
        if (
            None not in prev
            and all(v is not None for v in prev.values())
            and last_val not in ("", "-", "+", ".", "-.", "+.")
            and not (isinstance(last_val, str) and last_val.endswith(("e", "e-", "e+", "E", "E-", "E+")))
        ):
            yield prev


def _percentile(values: Sequence[Union[int, float]], pct: int):
    if not values:
        return 0
    ordered = sorted(values)
    idx = (len(ordered) * pct + 99) // 100 - 1
    return ordered[max(0, min(len(ordered) - 1, idx))]


def _safe_int(value: Any, default: int = 0) -> int:
    if value is None or value == "":
        return default
    try:
        return int(float(value))
    except (ValueError, TypeError):
        return default


def _safe_float(value: Any, default: float = 0.0) -> float:
    if value is None or value == "":
        return default
    try:
        v = float(value)
        return v if math.isfinite(v) else default
    except (ValueError, TypeError):
        return default


def _parse_flag_tokens(raw: Optional[str]) -> set[str]:
    if not raw:
        return set()
    tokens = set()
    for part in re.split(r"[,|;\s]+", raw.strip().lower()):
        if not part or part in ("none", "0", "-1", "false"):
            continue
        tokens.add(part)
        if "=" in part:
            k, v = part.split("=", 1)
            if v not in ("0", "false", "no", "none", ""):
                tokens.add(k)
                tokens.add(v)
    return tokens


def _parse_id_set(raw: Optional[str]) -> set[str]:
    if not raw:
        return set()
    out: set[str] = set()
    for tok in re.split(r"[,|;\s]+", raw.strip()):
        if tok and tok not in ("-1", "none", "None"):
            out.add(tok)
    return out


def shannon_entropy_bits(counts: Dict[Any, int]) -> float:
    total = sum(v for v in counts.values() if v > 0)
    if total <= 0:
        return 0.0
    h = 0.0
    for v in counts.values():
        if v > 0:
            p = v / total
            h -= p * math.log2(p)
    return max(0.0, h)


def normalized_shannon_entropy(counts: Dict[Any, int], num_classes: int) -> float:
    if num_classes <= 1:
        return 0.0
    total = sum(v for v in counts.values() if v > 0)
    if total <= 0:
        return 0.0
    h = shannon_entropy_bits(counts)
    return max(0.0, min(1.0, h / math.log2(num_classes)))


def jaccard_distance(set_a: set[Any], set_b: set[Any]) -> float:
    if not set_a and not set_b:
        return 0.0
    union = len(set_a | set_b)
    if union == 0:
        return 0.0
    return 1.0 - (len(set_a & set_b) / union)


def jensen_shannon_divergence(counts_p: Dict[Any, float], counts_q: Dict[Any, float]) -> float:
    """Base-2 Jensen-Shannon Divergence in [0, 1]."""
    tot_p = sum(v for v in counts_p.values() if v > 0)
    tot_q = sum(v for v in counts_q.values() if v > 0)
    if tot_p <= 0 and tot_q <= 0:
        return 0.0
    if tot_p <= 0 or tot_q <= 0:
        return 1.0
    keys = sorted(set(counts_p.keys()) | set(counts_q.keys()), key=repr)
    jsd = 0.0
    for k in keys:
        p = max(0.0, float(counts_p.get(k, 0.0))) / tot_p
        q = max(0.0, float(counts_q.get(k, 0.0))) / tot_q
        m = 0.5 * (p + q)
        if p > 0.0:
            jsd += 0.5 * p * math.log2(p / m)
        if q > 0.0:
            jsd += 0.5 * q * math.log2(q / m)
    return max(0.0, min(1.0, jsd))


def normalized_levenshtein_distance(seq_a: Sequence[Any], seq_b: Sequence[Any]) -> float:
    """Normalized Levenshtein edit distance in [0, 1] using O(min(m, n)) space."""
    m, n = len(seq_a), len(seq_b)
    if m == 0 and n == 0:
        return 0.0
    if m == 0 or n == 0:
        return 1.0
    if n > m:
        seq_a, seq_b = seq_b, seq_a
        m, n = n, m
    prev = list(range(n + 1))
    for i in range(1, m + 1):
        cur = [i] + [0] * n
        ai = seq_a[i - 1]
        for j in range(1, n + 1):
            cost = 0 if ai == seq_b[j - 1] else 1
            cur[j] = min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost)
        prev = cur
    return prev[n] / max(m, n)


def pearson_r(xs: Sequence[float], ys: Sequence[float]) -> float:
    n = min(len(xs), len(ys))
    if n < 2:
        return 0.0
    mx = sum(xs[:n]) / n
    my = sum(ys[:n]) / n
    vx = sum((xs[i] - mx) ** 2 for i in range(n))
    vy = sum((ys[i] - my) ** 2 for i in range(n))
    if vx <= 1e-12 or vy <= 1e-12:
        return 0.0
    cov = sum((xs[i] - mx) * (ys[i] - my) for i in range(n))
    return max(-1.0, min(1.0, cov / math.sqrt(vx * vy)))


def _average_ranks(values: Sequence[float]) -> List[float]:
    n = len(values)
    indexed = sorted(enumerate(values), key=lambda kv: kv[1])
    ranks = [0.0] * n
    i = 0
    while i < n:
        j = i
        while j + 1 < n and indexed[j + 1][1] == indexed[i][1]:
            j += 1
        avg_rank = 0.5 * (i + j) + 1.0
        for k in range(i, j + 1):
            ranks[indexed[k][0]] = avg_rank
        i = j + 1
    return ranks


def spearman_rho(xs: Sequence[float], ys: Sequence[float]) -> float:
    n = min(len(xs), len(ys))
    if n < 2:
        return 0.0
    return pearson_r(_average_ranks(xs[:n]), _average_ranks(ys[:n]))


def ols_slope(xs: Sequence[float], ys: Sequence[float]) -> float:
    n = min(len(xs), len(ys))
    if n < 2:
        return 0.0
    mx = sum(xs[:n]) / n
    my = sum(ys[:n]) / n
    vx = sum((xs[i] - mx) ** 2 for i in range(n))
    if vx <= 1e-12:
        return 0.0
    return sum((xs[i] - mx) * (ys[i] - my) for i in range(n)) / vx


def exact_sign_test_p(wins: int, losses: int) -> Tuple[float, float]:
    """Return (two_sided_p, one_sided_greater_p) for exact binomial sign test."""
    n = wins + losses
    if n <= 0:
        return 1.0, 1.0
    scale = 0.5 ** n
    one_sided = sum(math.comb(n, k) for k in range(wins, n + 1)) * scale
    tail = min(wins, losses)
    two_sided = min(1.0, 2.0 * sum(math.comb(n, k) for k in range(0, tail + 1)) * scale)
    return max(0.0, min(1.0, two_sided)), max(0.0, min(1.0, one_sided))


def wilcoxon_signed_rank_p(diffs: Sequence[float]) -> Tuple[float, float]:
    """Return (two_sided_p, one_sided_greater_p) for Wilcoxon signed-rank test.

    Uses exact dynamic programming over doubled integer ranks for n <= 45
    (handles ties exactly!) and continuity-corrected normal approximation for n > 45.
    """
    nz = [float(d) for d in diffs if abs(float(d)) > 1e-12]
    n = len(nz)
    if n == 0:
        return 1.0, 1.0
    abs_vals = [abs(d) for d in nz]
    ranks = _average_ranks(abs_vals)
    w_plus = sum(r for d, r in zip(nz, ranks) if d > 0.0)
    total_r = sum(ranks)

    if n <= 45:
        # Double ranks so half-ranks from ties become exact integers
        int_ranks = [int(round(2.0 * r)) for r in ranks]
        w_obs = int(round(2.0 * w_plus))
        max_sum = sum(int_ranks)
        dp = [0] * (max_sum + 1)
        dp[0] = 1
        cur_max = 0
        for r in int_ranks:
            for s in range(cur_max, -1, -1):
                dp[s + r] += dp[s]
            cur_max += r
        total_outcomes = 1 << n
        p_greater = sum(dp[s] for s in range(w_obs, max_sum + 1)) / total_outcomes
        p_less = sum(dp[s] for s in range(0, w_obs + 1)) / total_outcomes
        p_two = min(1.0, 2.0 * min(p_greater, p_less))
        return max(0.0, min(1.0, p_two)), max(0.0, min(1.0, p_greater))

    # Continuity-corrected normal approximation with tie adjustment
    tie_counts = Counter(abs_vals)
    tie_adj = sum(t * (t * t - 1) for t in tie_counts.values() if t > 1)
    mean_w = 0.5 * total_r
    var_w = (n * (n + 1) * (2 * n + 1) - 0.5 * tie_adj) / 24.0
    if var_w <= 1e-12:
        return 1.0, 1.0
    sd_w = math.sqrt(var_w)
    z_greater = (w_plus - mean_w - 0.5) / sd_w
    p_greater = 0.5 * math.erfc(z_greater / math.sqrt(2.0))
    z_two = (abs(w_plus - mean_w) - 0.5) / sd_w
    p_two = math.erfc(max(0.0, z_two) / math.sqrt(2.0))
    return max(0.0, min(1.0, p_two)), max(0.0, min(1.0, p_greater))


def _power_index(cities: Union[int, float], strength: Union[int, float]) -> float:
    return 100.0 * float(cities) + 0.15 * float(strength)


def _count_sign_flips(deltas: Sequence[float], threshold: float = 0.01) -> int:
    last_sign = 0
    flips = 0
    for d in deltas:
        if d >= threshold:
            sign = 1
        elif d <= -threshold:
            sign = -1
        else:
            continue
        if last_sign != 0 and sign != last_sign:
            flips += 1
        last_sign = sign
    return flips


_COUNTRY_TAG_SEATS: Dict[str, int] = {
    "fra": 0,
    "gbr": 1,
    "aus": 2,
    "esp": 3,
    "rus": 4,
    "tur": 5,
    "ott": 5,
    "pru": 6,
}


def _unmix64_splitmix(z: int) -> int:
    z &= (1 << 64) - 1
    z ^= (z >> 31) ^ (z >> 62)
    z = (z * 0x319642B2D24D8EC3) & ((1 << 64) - 1)
    z ^= (z >> 27) ^ (z >> 54)
    z = (z * 0x96DE1B173F119089) & ((1 << 64) - 1)
    z ^= (z >> 30) ^ (z >> 60)
    return z


def _recover_seed_from_initial_save(save_path: Path) -> Optional[str]:
    if not save_path.is_file():
        return None
    try:
        b = save_path.read_bytes()
    except OSError:
        return None
    if len(b) < 64 or not b.startswith(b"EW4CPPS\x00"):
        return None
    start = max(16, len(b) - 1024)
    for off in range(len(b) - 20, start - 1, -1):
        br, sr = struct.unpack_from("<QQ", b, off)
        if 0 < br < (1 << 31):
            for k in range(256):
                s0 = (sr - k * 0x9E3779B97F4A7C15) & ((1 << 64) - 1)
                val = _unmix64_splitmix(s0) ^ 0x517CC1B727220A95
                if val == br:
                    return str(val)
    return None


def _authoritative_folder_witnesses(folder: Path) -> Dict[str, Any]:
    from .combat_and_endgame import _decode_ew4save_summary
    save_seed = _recover_seed_from_initial_save(folder / "initial.ew4save")
    init_sv, fin_sv = _decode_ew4save_summary(folder / "initial.ew4save"), _decode_ew4save_summary(folder / "final.ew4save")
    init_seat = init_sv.get("human_seat") if init_sv is not None else None
    fin_seat = fin_sv.get("human_seat") if fin_sv is not None else None
    tm_seat: Optional[int] = None
    r1doc_sig: Optional[str] = None
    tm_p = folder / "theater-metrics.tsv"
    if tm_p.is_file():
        tm_all = list(records(tm_p))
        psu_seats = sorted({s for r in tm_all if (s := _safe_int(r.get("seat"), -1)) >= 0 and _safe_int(r.get("player_sector_units"), 0) > 0})
        if len(psu_seats) == 1:
            tm_seat = psu_seats[0]
        r1_docs = sorted((_safe_int(r.get("seat"), -1), str(r.get("doctrine", "")).strip()) for r in tm_all if _safe_int(r.get("round"), 0) == 1 and _safe_int(r.get("seat"), -1) >= 0)
        if len(r1_docs) == 32:
            r1doc_sig = f"r1doc:{hashlib.sha256('|'.join(f'{s}:{d}' for s, d in r1_docs).encode('utf-8')).hexdigest()[:12]}"
    cmd_seat: Optional[int] = None
    cmd_p = folder / "commands.tsv"
    if cmd_p.is_file():
        c_fields = _tsv_fieldnames(cmd_p)
        if "delegated" in c_fields and "seat" in c_fields:
            nd_seats = sorted({s for r in records(cmd_p) if r.get("delegated") is not None and (s := _safe_int(r.get("seat"), -1)) >= 0 and str(r.get("delegated", "")).strip().lower() in ("0", "false", "no")})
            if len(nd_seats) == 1:
                cmd_seat = nd_seats[0]
        elif "kind" in c_fields and "seat" in c_fields:
            c_rows = [r for r in records(cmd_p) if r.get("source") is not None]
            nd_seats = sorted({s for r in c_rows if (s := _safe_int(r.get("seat"), -1)) >= 0 and (k := str(r.get("kind", "")).strip()) and k.isascii() and k.replace("_", "").isalpha()})
            if len(nd_seats) == 1:
                cmd_seat = nd_seats[0]
    w_pairs = [(lbl, sv) for lbl, sv in (("initial.ew4save", init_seat), ("final.ew4save", fin_seat), ("theater-metrics", tm_seat), ("commands", cmd_seat)) if sv is not None]
    witness_conflict: Optional[str] = None
    if len({sv for _, sv in w_pairs}) > 1:
        witness_conflict = f"{w_pairs[0][0]} focal seat {w_pairs[0][1]} != {next(l for l, v in w_pairs if v != w_pairs[0][1])} focal seat {next(v for _, v in w_pairs if v != w_pairs[0][1])} in {folder}"
    init_scen = init_sv.get("world_scenario") if init_sv is not None else None
    fin_scen = fin_sv.get("world_scenario") if fin_sv is not None else None
    if witness_conflict is None and init_scen is not None and fin_scen is not None and init_scen != fin_scen:
        witness_conflict = f"initial.ew4save scenario {init_scen} != final.ew4save scenario {fin_scen} in {folder}"
    ledger_seat = w_pairs[0][1] if w_pairs else None
    return {"save_seed": save_seed, "save_seat": (fin_seat if fin_seat is not None else init_seat), "save_scenario": (fin_scen if fin_scen is not None else init_scen), "init_round": (init_sv.get("round") if init_sv is not None else None), "tm_seat": tm_seat, "cmd_seat": cmd_seat, "ledger_seat": ledger_seat, "r1doc_sig": r1doc_sig, "witness_conflict": witness_conflict}


def _infer_folder_seed_and_seat(folder: Path) -> Tuple[Optional[str], Optional[int]]:
    wit = _authoritative_folder_witnesses(folder)
    hint_seed = wit["save_seed"]
    if hint_seed is None:
        m_s = re.search(
            r"(?:^|[_-])(?:seed[_-]?|s)(\d{3,6})(?:$|[_-])|^\d{2}-(\d{3,6})(?:$|[_-])",
            folder.name,
            re.IGNORECASE,
        )
        hint_seed = (m_s.group(1) or m_s.group(2)) if m_s else None
    if hint_seed is None and wit["r1doc_sig"] is not None:
        hint_seed = wit["r1doc_sig"]

    hint_seat: Optional[int] = wit["ledger_seat"]
    if hint_seat is None:
        m_c = re.search(r"(?:^|[_-])(fra|gbr|aus|esp|rus|tur|ott|pru)(?:$|[_-])", folder.name.lower())
        if m_c:
            hint_seat = _COUNTRY_TAG_SEATS[m_c.group(1)]
    return hint_seed, hint_seat


def _folder_campaign_identity(folder: Path) -> Dict[str, Any]:
    out_id: Dict[str, Any] = {}
    exp_path = folder / "experiment.tsv"
    exp_scenario: Optional[str] = None
    has_adv_col = False
    if exp_path.is_file():
        exp_rows = list(records(exp_path))
        if exp_rows:
            has_adv_col = "advisor_seed" in exp_rows[0]
            if exp_rows[0].get("scenario") not in (None, ""):
                exp_scenario = str(exp_rows[0]["scenario"]).strip()
            if exp_rows[0].get("seed") not in (None, ""):
                out_id["exp_seed"] = str(exp_rows[0]["seed"]).strip()
            if exp_rows[0].get("advisor_seed") not in (None, ""):
                out_id["exp_advisor_seed"] = str(exp_rows[0]["advisor_seed"]).strip()
            if exp_rows[0].get("seat") not in (None, ""):
                out_id["exp_seat"] = _safe_int(exp_rows[0]["seat"], 0)
    wit = _authoritative_folder_witnesses(folder)
    hint_seed_fb, hint_seat_fb = _infer_folder_seed_and_seat(folder)
    out_id["save_seed"] = wit["save_seed"]
    out_id["ledger_seat"] = wit["ledger_seat"]
    out_id["r1doc_sig"] = wit["r1doc_sig"]
    conflict_reasons: List[str] = []
    if wit["witness_conflict"]:
        conflict_reasons.append(str(wit["witness_conflict"]))
    exp_seed = out_id.get("exp_seed")
    exp_seat = out_id.get("exp_seat")
    if exp_scenario is not None and wit["save_scenario"] is not None and exp_scenario != wit["save_scenario"]:
        is_legacy_mid_resume = not has_adv_col and wit["init_round"] is not None and int(wit["init_round"]) > 1 and exp_scenario == "world1805-v3.btl" and wit["save_scenario"] == "world1805-theater.btl"
        if not is_legacy_mid_resume:
            conflict_reasons.append(f"experiment.tsv scenario {exp_scenario} != checkpoint scenario {wit['save_scenario']} in {folder}")
    if exp_seed is not None and wit["save_seed"] is not None and str(exp_seed) != str(wit["save_seed"]):
        conflict_reasons.append(f"experiment.tsv seed {exp_seed} != initial.ew4save seed {wit['save_seed']} in {folder}")
    if exp_seat is not None and wit["ledger_seat"] is not None and int(exp_seat) != int(wit["ledger_seat"]):
        conflict_reasons.append(f"experiment.tsv seat {exp_seat} != telemetry focal seat {wit['ledger_seat']} in {folder}")
    if conflict_reasons:
        out_id["sidecar_conflict"] = "; ".join(conflict_reasons)
        out_id["hint_seed"] = wit["save_seed"] if wit["save_seed"] is not None else (wit["r1doc_sig"] if wit["r1doc_sig"] is not None else hint_seed_fb)
        out_id["hint_seat"] = wit["ledger_seat"] if wit["ledger_seat"] is not None else hint_seat_fb
    else:
        out_id["hint_seed"] = exp_seed if exp_seed is not None else (hint_seed_fb if hint_seed_fb is not None else (f"adv:{out_id['exp_advisor_seed']}" if out_id.get("exp_advisor_seed") is not None else None))
        out_id["hint_seat"] = exp_seat if exp_seat is not None else hint_seat_fb
    init_save = folder / "initial.ew4save"
    if init_save.is_file():
        out_id["initial_save_sha256"] = hashlib.sha256(init_save.read_bytes()).hexdigest()
    return out_id


def _normalize_declared_seeds(expected_seeds: Any) -> Tuple[Optional[List[str]], Optional[str]]:
    if expected_seeds is None:
        return None, None
    if not isinstance(expected_seeds, (list, tuple)) or len(expected_seeds) == 0:
        return None, "declared seeds must be a non-empty list"
    out_s: List[str] = []
    for item in expected_seeds:
        if isinstance(item, bool) or item is None:
            return None, "invalid empty or boolean item in declared seeds"
        sv = str(item).strip()
        if not sv:
            return None, "invalid empty item in declared seeds"
        out_s.append(sv)
    if len(out_s) != len(set(out_s)):
        return out_s, "duplicate seed ID in declared seeds"
    return out_s, None


def _resolve_batch_path(raw_p: Any, base_dir: Optional[Path]) -> Any:
    if isinstance(raw_p, dict) and isinstance(raw_p.get("folder"), str):
        fp = Path(raw_p["folder"])
        if not fp.is_absolute() and base_dir is not None:
            return {**raw_p, "folder": _resolve_batch_path(raw_p["folder"], base_dir)}
        return raw_p
    if not isinstance(raw_p, (str, Path)):
        return raw_p
    p = Path(raw_p)
    if p.is_absolute() or base_dir is None:
        return raw_p
    cand = base_dir / p
    if cand.exists():
        return str(cand.resolve())
    if base_dir.parent != base_dir and (base_dir.parent / p).exists():
        return str((base_dir.parent / p).resolve())
    return str(os.path.abspath(str(cand)))


def _same_tsv_records(p1: Path, p2: Path) -> bool:
    b1 = p1.read_bytes()
    b2 = p2.read_bytes()
    if b1.startswith(b"\xef\xbb\xbf"):
        b1 = b1[3:]
    if b2.startswith(b"\xef\xbb\xbf"):
        b2 = b2[3:]
    b1 = b1.replace(b"\r\n", b"\n").replace(b"\r", b"\n")
    b2 = b2.replace(b"\r\n", b"\n").replace(b"\r", b"\n")
    if b1 == b2:
        return True
    try:
        return list(records(p1)) == list(records(p2))
    except (OSError, ValueError, csv.Error):
        return False


def _norm_tsv_bytes(p: Path) -> bytes:
    b = p.read_bytes()
    if b.startswith(b"\xef\xbb\xbf"):
        b = b[3:]
    return b.replace(b"\r\n", b"\n").replace(b"\r", b"\n")


def _has_tsv_data_bytes(norm_b: bytes) -> bool:
    nl = norm_b.find(b"\n")
    return nl >= 0 and bool(norm_b[nl + 1 :].strip())


def _tsv_relation(p1: Path, p2: Path) -> str:
    try:
        b1 = _norm_tsv_bytes(p1)
        b2 = _norm_tsv_bytes(p2)
    except OSError:
        return "DISAGREE"
    if not _has_tsv_data_bytes(b1) or not _has_tsv_data_bytes(b2):
        return "EMPTY"
    if b1 == b2:
        return "EQUAL"
    if b1.startswith(b2) or b2.startswith(b1):
        return "PREFIX"
    try:
        r1 = list(records(p1))
        r2 = list(records(p2))
    except (OSError, ValueError, csv.Error):
        return "DISAGREE"
    if not r1 or not r2:
        return "EMPTY"
    if len(r1) == len(r2) and r1 == r2:
        return "EQUAL"
    sh_b, lg_b, sh_r, lg_r = (b1, b2, r1, r2) if len(b1) <= len(b2) else (b2, b1, r2, r1)
    if len(sh_r) <= len(lg_r) and lg_r[: len(sh_r)] == sh_r:
        return "PREFIX"
    if not sh_b.endswith(b"\n") and len(sh_r) <= len(lg_r) and lg_r[: len(sh_r) - 1] == sh_r[:-1]:
        sh_tail = sh_b[sh_b.rfind(b"\n") + 1 :]
        lg_lines = lg_b.splitlines()
        if len(sh_r) < len(lg_lines) and lg_lines[len(sh_r)].startswith(sh_tail):
            return "PREFIX"
    return "DISAGREE"


def _tsv_is_same_or_prefix(p1: Path, p2: Path, *, allow_prefix: bool = False) -> bool:
    rel = _tsv_relation(p1, p2)
    if rel == "EQUAL":
        return True
    if allow_prefix and rel == "PREFIX":
        return True
    return False


def _same_campaign_observation(d1: Path, d2: Path) -> bool:
    if os.path.normcase(os.path.abspath(str(d1))) == os.path.normcase(os.path.abspath(str(d2))):
        return True
    if not (d1.is_dir() and d2.is_dir()):
        return False
    f1_fin = d1 / "final.ew4save"
    f2_fin = d2 / "final.ew4save"
    is_synth_1 = f1_fin.is_file() and f1_fin.stat().st_size == 8 and f1_fin.read_bytes() == b"EW4SYNTH"
    is_synth_2 = f2_fin.is_file() and f2_fin.stat().st_size == 8 and f2_fin.read_bytes() == b"EW4SYNTH"
    r1_exp = list(records(d1 / "experiment.tsv")) if (d1 / "experiment.tsv").is_file() else []
    r2_exp = list(records(d2 / "experiment.tsv")) if (d2 / "experiment.tsv").is_file() else []
    if is_synth_1 and is_synth_2 and r1_exp and r2_exp:
        if (r1_exp[0].get("seed"), r1_exp[0].get("tuning")) != (r2_exp[0].get("seed"), r2_exp[0].get("tuning")):
            return False
    cfg_keys = ("scenario", "seat", "seed", "advisor_seed", "player_policy", "enemy_policy", "domination", "steady", "tuning")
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
            rel = _tsv_relation(p1, p2)
            prim_rels[fn] = rel
            if rel == "DISAGREE":
                return False
    aux_rels: Dict[str, str] = {}
    for fn in ("theater-metrics.tsv", "cities.tsv", "merit-ledger.tsv", "unit-lineage.tsv", "honors.tsv", "diplomacy-events.tsv"):
        p1, p2 = d1 / fn, d2 / fn
        if p1.is_file() and p2.is_file():
            rel = _tsv_relation(p1, p2)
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
