"""Core taxonomies, pure-Python statistics, TSV readers, and campaign identity helpers."""
from __future__ import annotations

import builtins
from collections import Counter
import csv
from functools import lru_cache
from itertools import islice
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

TACTICAL_CLASSES: Tuple[str, ...] = ("siege_breach", "encirclement_flank", "focus_fire", "amphibious_landing", "fortified_defense", "fighting_withdrawal", "recon_probe")
TACTICAL_CLASS_SET = set(TACTICAL_CLASSES)
LEGACY_COARSE_KINDS: Tuple[str, ...] = ("move", "attack", "card", "trade", "reform", "repair", "dispatch", "steady_attack")
LEGACY_COARSE_KIND_SET = set(LEGACY_COARSE_KINDS)

COMMAND_KIND_NORMALIZE: Dict[str, str] = {
    "1": "move", "move": "move",
    "3": "attack", "attack": "attack",
    "10": "steady_attack", "steady_attack": "steady_attack",
    "4": "card", "card": "card",
    "9": "commander", "commander": "commander",
    "11": "manufacture", "manufacture": "manufacture",
    "12": "dispatch", "dispatch": "dispatch",
    "13": "trade", "trade": "trade",
    "15": "reform", "reform": "reform",
    "17": "repair", "repair": "repair",
    "aid": "aid",
    "diplomacy": "diplomacy",
    "end": "end",
}

HIGH_LEVERAGE_KINDS = {
    "attack", "steady_attack", "card", "commander",
    "trade", "reform", "repair", "dispatch", "manufacture",
    "aid", "diplomacy",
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
        "capture", "city_capture", "siege", "flank", "frontline", "combat", "withdrawal",
        "diplomacy", "production", "high_leverage", "amphibious", "recon", "focus_fire", "objective",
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
    """Yield committed TSV records. Ignore the final physical line until its terminator arrives."""
    raw = Path(path).read_bytes()
    if not raw.endswith((b"\n", b"\r")):
        raw = raw[:max(raw.rfind(b"\n"), raw.rfind(b"\r")) + 1]
    stream = io.StringIO(raw.decode("utf-8-sig"), newline="")
    yield from csv.DictReader(stream, delimiter="\t")


def _last_focal_interval(turns: Path, seat: int, total: Optional[int], played: set[int], *, final_round: Optional[int] = None, turn_rows=None):
    """Bind the last focal interval (zeroes for AI-only play) and the final country-turn round."""
    if total is None and not played:
        return None
    end, last_round, last_country = 0, 0, -1
    focal = (0, 0, 0)
    covered_rounds = set()
    for row in (records(turns) if turn_rows is None else turn_rows):
        first, following = _safe_int(row.get("first_step"), -1), _safe_int(row.get("next_step"), -1)
        rnd, country = _safe_int(row.get("round")), _safe_int(row.get("country"), -1)
        if first != end or following <= first or rnd < 1 or not 0 <= country < 32:
            return None
        if last_round and not (rnd == last_round + 1 or (rnd == last_round and country > last_country)):
            return None
        end, last_round, last_country = following, rnd, country
        covered_rounds.add(rnd)
        if country == seat:
            focal = (rnd, first, end)
    if not end or not played.issubset(covered_rounds):
        return None
    if total is not None and end > total:
        return None
    if end != total:
        bound = max(played, default=0) if final_round is None else final_round
        if not played or last_round != bound or last_country < seat:
            return None
    return (*focal, last_round)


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


_COUNTRY_TAG_SEATS: Dict[str, int] = {"fra": 0, "gbr": 1, "aus": 2, "esp": 3, "rus": 4, "tur": 5, "ott": 5, "pru": 6}


def _mix64_splitmix(z: int) -> int:
    m = (1 << 64) - 1
    z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & m
    z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & m
    return (z ^ (z >> 31)) & m


def _unmix64_splitmix(z: int) -> int:
    z &= (1 << 64) - 1
    z ^= (z >> 31) ^ (z >> 62)
    z = (z * 0x319642B2D24D8EC3) & ((1 << 64) - 1)
    z ^= (z >> 27) ^ (z >> 54)
    z = (z * 0x96DE1B173F119089) & ((1 << 64) - 1)
    return z ^ (z >> 30) ^ (z >> 60)


@lru_cache(maxsize=1024)
def _recover_seed_from_rng(br: int, sr: int, b_round: int = 1) -> Optional[str]:
    """Match the native two-stream recovery domain, including late checkpoints."""
    mask, salt = (1 << 64) - 1, 0x517CC1B727220A95
    s = sr
    baby = None
    for _ in range(65536):
        cand = _unmix64_splitmix(s) ^ salt
        if cand <= 0xFFFFFFFF and (_mix64_splitmix(cand ^ salt) or salt) == s:
            initial = cand if cand < 0x80000000 else (0xFFFFFFFF00000000 | cand)
            if initial == br:
                return str(cand)
            if baby is None:
                baby = set()
                cur = (br * 214012 + 2531011) & mask
                for _ in range(1024):
                    baby.add(cur)
                    cur = (cur * 0x33532B79B9B33155) & mask
            g = (initial * 214012 + 2531011) & mask
            for _ in range(1024):
                if g in baby:
                    return str(cand)
                g = (g * 0xB6D0475C1673D001) & mask
        s = (s - 0x9E3779B97F4A7C15) & mask
    return None


def _recover_seed_from_initial_save(save_path: Path) -> Optional[str]:
    if not save_path.is_file():
        return None
    try:
        b = save_path.read_bytes()
    except OSError:
        return None
    if len(b) < 64 or not b.startswith(b"EW4CPPS\x00"):
        return None
    m64, salt = (1 << 64) - 1, 0x517CC1B727220A95
    for off in range(len(b) - 20, max(16, len(b) - 1024) - 1, -1):
        br, sr = struct.unpack_from("<QQ", b, off)
        if (br >> 31) in (0, 0x1FFFFFFFF):
            c0 = br & 0xFFFFFFFF
            s0 = (mx0 if (mx0 := _mix64_splitmix((c0 ^ salt) & m64)) != 0 else salt)
            if (((sr - s0) * 0xF1DE83E19937733D) & m64) < 256:
                return str(c0)
    return None


_RECORDING_FIELDS = ("focal_seat", "campaign_seed", "advisor_seed", "recorded_scenario")


def _recording_identity(folder: Path):
    identity, marked = None, False
    for name in ("rounds.tsv", "country-turns.tsv", "commands.tsv"):
        path = folder / name
        if not path.is_file() or "focal_seat" not in _tsv_fieldnames(path):
            continue
        marked = True
        for row in records(path):
            entry = tuple(row.get(field) for field in _RECORDING_FIELDS)
            if None in entry:  # An interrupted row carries no complete identity.
                continue
            seat, seed, advisor, scenario = entry
            if not (_uint32(seat) and (seed == "" or _uint32(seed)) and _uint32(advisor) and scenario):
                return None, marked, f"Invalid recording identity in {path}"
            if identity is not None and entry != identity:
                return None, marked, f"Conflicting recording identity in {path}"
            identity = entry
    return identity, marked, None


def _uint32(value: str) -> bool:
    return bool(re.fullmatch(r"0|[1-9][0-9]{0,9}", value)) and int(value) <= 0xFFFFFFFF


def _authoritative_folder_witnesses(folder: Path, requested_seat: Optional[int] = None) -> Dict[str, Any]:
    from .combat_and_endgame import _decode_ew4save_summary
    init_sv, fin_sv = _decode_ew4save_summary(folder / "initial.ew4save"), _decode_ew4save_summary(folder / "final.ew4save")
    def recovered(save):
        if save and save["strategy_rng"] is not None:
            return _recover_seed_from_rng(save["battle_rng"], save["strategy_rng"], save["round"])
        return None
    init_seed, fin_seed = recovered(init_sv), recovered(fin_sv)
    save_seed = verified_seed = init_seed if init_sv else fin_seed
    if not init_sv and not fin_sv:
        save_seed = _recover_seed_from_initial_save(folder / "initial.ew4save")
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
    recorded, marked, conflict = _recording_identity(folder)
    w_pairs = [(name, seat) for name, seat in (("initial.ew4save", init_seat), ("final.ew4save", fin_seat),
               ("theater-metrics", tm_seat), ("commands", cmd_seat)) if seat is not None]
    if recorded:
        w_pairs.append(("recording", int(recorded[0])))
    ledger_seat = w_pairs[0][1] if w_pairs else None
    for name, seat in w_pairs:
        if seat != ledger_seat:
            conflict = f"{name} focal seat {seat} != {w_pairs[0][0]} focal seat {ledger_seat} in {folder}"
    if init_seed is not None and fin_seed is not None and init_seed != fin_seed:
        conflict = f"initial.ew4save seed {init_seed} != final.ew4save seed {fin_seed} in {folder}"
    init_scen = init_sv.get("world_scenario") if init_sv else None
    fin_scen = fin_sv.get("world_scenario") if fin_sv else None
    if init_scen and fin_scen and init_scen != fin_scen:
        conflict = f"initial.ew4save scenario {init_scen} != final.ew4save scenario {fin_scen} in {folder}"
    decoded_world = bool(init_scen or fin_scen)
    if recorded and decoded_world:
        if (save_seed is not None and recorded[1] != save_seed) or recorded[3] != (init_scen or fin_scen):
            conflict = f"Recording identity disagrees with checkpoint in {folder}"
        if init_scen and init_sv.get("strategy_rng") is not None and init_seed is None and recorded[1]:
            conflict = f"Recording claims an unrecoverable checkpoint seed in {folder}"
    ct_path = folder / "country-turns.tsv"
    turn = next(records(ct_path), {}) if ct_path.is_file() else {}
    round_path = folder / "rounds.tsv"
    if not w_pairs:
        first_country = _safe_int(turn.get("country"), -1)
        starts_in_round_one = turn.get("round") == "1" and turn.get("first_step") == "0"
        if starts_in_round_one and first_country == 0:
            ledger_seat = 0  # Wrapping the country cursor would already have advanced the round.
        else:
            opening = list(islice(records(round_path), 32)) if round_path.is_file() else []
            active = ("issued", "depot_stock", "manufacturing", "in_transit", "kills")
            initial = [r for r in opening if r.get("round") == opening[0].get("round") and r.get("units_created") == "0"]
            progressed = initial and (initial[0]["round"] != "1" or any(
                _safe_int(r.get(k)) > 0 for r in initial for k in active
            ))
            if turn:
                # A pristine R7 opening may declare a nonzero seat even before its roster
                # row arrives. Keep the declaration in the sidecar; the cursor is no witness.
                sidecar = folder / "experiment.tsv"
                meta = next(records(sidecar), {}) if sidecar.is_file() else {}
                legacy_opening = (not marked and "advisor_seed" not in meta and starts_in_round_one
                                  and bool(initial) and not progressed and meta.get("seat") == str(first_country))
                if not legacy_opening:
                    conflict = f"First acting country {first_country} cannot identify the focal seat in {folder}"
            elif progressed:
                conflict = f"Continued snapshot has no focal seat witness in {folder}"
    if marked and not recorded and ledger_seat is None:
        conflict = f"Incomplete recording identity in {folder}"
    if conflict is None and (marked or (folder / "experiment.tsv").is_file()):
        from .observatory_and_synth import _check_unterminated_identity_tails
        conflict = _check_unterminated_identity_tails(folder, recorded, init_sv, fin_sv, save_seed, init_seed,
                                                    ledger_seat=ledger_seat, requested_seat=requested_seat, marked=marked)
    sv_any = init_sv if init_sv is not None else fin_sv
    return {
        "save_seed": save_seed, "save_seat": fin_seat if fin_seat is not None else init_seat,
        "save_scenario": fin_scen or init_scen, "save_ver": sv_any.get("ver") if sv_any else None,
        "save_domination": sv_any.get("domination") if sv_any else None,
        "save_content": sv_any.get("content_id") if sv_any else None,
        "init_round": init_sv.get("round") if init_sv else None,
        # The observation limit stops the native recorder at the next opening.
        "final_played_round": fin_sv["round"] - int(fin_sv["player_won"] is None) if fin_sv else None,
        "tm_seat": tm_seat, "cmd_seat": cmd_seat, "ledger_seat": ledger_seat,
        "r1doc_sig": r1doc_sig, "witness_conflict": conflict, "recorded": recorded,
        "marked": marked, "decoded_world": decoded_world, "verified_seed": verified_seed,
        "turn_round": _safe_int(turn.get("round")),
    }


def _infer_folder_seed_and_seat(folder: Path, wit=None) -> Tuple[Optional[str], Optional[int]]:
    if wit is None:
        wit = _authoritative_folder_witnesses(folder)
    if wit["decoded_world"] or wit["marked"]:
        recorded = wit["recorded"]
        return wit["verified_seed"] or (recorded[1] if recorded else None) or None, wit["ledger_seat"]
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


def _folder_campaign_identity(folder: Path, requested_seat: Optional[int] = None) -> Dict[str, Any]:
    out_id: Dict[str, Any] = {}
    path = folder / "experiment.tsv"
    rows = list(records(path)) if path.is_file() else []
    row = rows[0] if rows else {}
    wit = _authoritative_folder_witnesses(folder, requested_seat)
    rec = wit["recorded"]
    conflict_reasons = [wit["witness_conflict"]] if wit["witness_conflict"] else []
    headers = _tsv_fieldnames(path) if path.is_file() else ()
    if len(rows) > 1 or len(headers) != len(set(headers)) or None in row:
        conflict_reasons.append(f"Ambiguous experiment identity in {path}")
    has_adv_col = "advisor_seed" in row
    exp_scenario, exp_content = row.get("scenario"), row.get("content")
    exp_dom = _safe_int(row["domination"], -1) if row.get("domination") else None
    exp_seed, exp_seat = row.get("seed") or None, None
    if row.get("seat") not in ("", None):
        if _uint32(row["seat"]):
            exp_seat = out_id["exp_seat"] = int(row["seat"])
        else:
            conflict_reasons.append(f"Invalid experiment seat in {path}")
    if has_adv_col:
        if not _uint32(row.get("advisor_seed") or "") or (exp_seed and not _uint32(exp_seed)):
            conflict_reasons.append(f"Invalid experiment seed in {path}")
        elif rec and row["advisor_seed"] == rec[2]:
            out_id["exp_advisor_seed"] = rec[2]
        if wit["ledger_seat"] is None:
            conflict_reasons.append(f"Missing focal seat witness in {folder}")
    if rec and row and tuple(row.get(k) for k in ("seat", "seed", "advisor_seed", "scenario")) != rec:
        conflict_reasons.append(f"experiment.tsv disagrees with recorded focal seat {rec[0]}, seeds or scenario in {folder}")
    if (wit["marked"] or has_adv_col) and exp_scenario and not rec and not wit["save_scenario"]:
        conflict_reasons.append(f"Missing scenario witness in {folder}")
    hint_seed_fb, hint_seat_fb = _infer_folder_seed_and_seat(folder, wit)
    out_id.update(save_seed=wit["save_seed"], ledger_seat=wit["ledger_seat"], r1doc_sig=wit["r1doc_sig"], recorded_identity=wit["marked"])
    out_id["final_played_round"] = wit["final_played_round"]
    out_id["native_recording"] = wit["marked"] or "advisor_seed" in headers
    if exp_scenario is not None and wit["save_scenario"] is not None and exp_scenario != wit["save_scenario"]:
        is_leg = (not has_adv_col and wit["save_ver"] == 26 and (wit["init_round"] or 0) > 1
                  and exp_scenario == "world1805-v3.btl" and wit["save_scenario"] == "world1805-theater.btl"
                  and exp_dom == wit["save_domination"] and exp_content == wit["save_content"])
        if not is_leg:
            conflict_reasons.append(f"experiment.tsv scenario {exp_scenario} != checkpoint scenario {wit['save_scenario']} in {folder}")
    if exp_seed is not None and wit["save_seed"] is not None and str(exp_seed) != str(wit["save_seed"]):
        conflict_reasons.append(f"experiment.tsv seed {exp_seed} != initial.ew4save seed {wit['save_seed']} in {folder}")
    if exp_seat is not None and wit["ledger_seat"] is not None and int(exp_seat) != int(wit["ledger_seat"]):
        conflict_reasons.append(f"experiment.tsv seat {exp_seat} != telemetry focal seat {wit['ledger_seat']} in {folder}")
    known_seed = wit["verified_seed"] or (rec[1] if rec else None) or None
    unbound_seed = known_seed is None and (wit["decoded_world"] or wit["marked"] or has_adv_col or wit["turn_round"] > 1)
    if unbound_seed and exp_seed and (wit["decoded_world"] or rec):
        conflict_reasons.append(f"experiment.tsv claims an unrecoverable campaign seed in {folder}")
    if exp_seed is not None and not unbound_seed:
        out_id["exp_seed"] = exp_seed
    if conflict_reasons:
        out_id["sidecar_conflict"] = "; ".join(conflict_reasons)
    evidence_seed = known_seed or wit["save_seed"] or wit["r1doc_sig"] or hint_seed_fb
    out_id["hint_seed"] = None if unbound_seed else (evidence_seed if conflict_reasons else exp_seed or evidence_seed)
    out_id["hint_seat"] = wit["ledger_seat"] if wit["ledger_seat"] is not None else (exp_seat if exp_seat is not None else hint_seat_fb)
    out_id["cohort_seed"] = out_id["hint_seed"]
    out_id["seed_unknown"] = unbound_seed and (wit["decoded_world"] or rec is not None)
    out_id["scenario"] = wit["save_scenario"] or (rec[3] if rec else exp_scenario)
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
        if isinstance(item, bool) or item is None or not (sv := str(item).strip()):
            return None, "invalid empty or boolean item in declared seeds"
        out_s.append(sv)
    return (out_s, "duplicate seed ID in declared seeds") if len(out_s) != len(set(out_s)) else (out_s, None)


def _resolve_batch_path(raw_p: Any, base_dir: Optional[Path]) -> Any:
    if isinstance(raw_p, dict) and isinstance(raw_p.get("folder"), str):
        return {**raw_p, "folder": _resolve_batch_path(raw_p["folder"], base_dir)} if (not Path(raw_p["folder"]).is_absolute() and base_dir is not None) else raw_p
    if not isinstance(raw_p, (str, Path)):
        return raw_p
    p = Path(raw_p)
    if p.is_absolute() or base_dir is None:
        return raw_p
    if (cand := base_dir / p).exists():
        return str(cand.resolve())
    if base_dir.parent != base_dir and (base_dir.parent / p).exists():
        return str((base_dir.parent / p).resolve())
    return str(os.path.abspath(str(cand)))


def _same_tsv_records(p1: Path, p2: Path) -> bool:
    b1, b2 = _norm_tsv_bytes(p1), _norm_tsv_bytes(p2)
    if b1 == b2:
        return True
    if not (b1.endswith(b"\n") and b2.endswith(b"\n")):
        return b1.rstrip(b"\n") == b2.rstrip(b"\n")
    try:
        return list(records(p1)) == list(records(p2))
    except (OSError, ValueError, csv.Error):
        return False


def _norm_tsv_bytes(p: Path) -> bytes:
    b = p.read_bytes()
    if b.startswith(b"\xef\xbb\xbf"):
        b = b[3:]
    b = b.replace(b"\r\n", b"\n").replace(b"\r", b"\n")
    header = b[:b.find(b"\n")]
    if header.endswith(("\t" + "\t".join(_RECORDING_FIELDS)).encode()):
        # Compare gameplay columns across recorder generations, including a torn last row.
        count = header.count(b"\t") + 1 - len(_RECORDING_FIELDS)
        return b"\n".join(b"\t".join(line.split(b"\t", count)[:count]) for line in b.split(b"\n"))
    return b


def _has_tsv_data_bytes(norm_b: bytes) -> bool:
    nl = norm_b.find(b"\n")
    return nl >= 0 and bool(norm_b[nl + 1 :].strip())


def _tsv_relation(p1: Path, p2: Path) -> str:
    try:
        b1, b2 = _norm_tsv_bytes(p1), _norm_tsv_bytes(p2)
    except OSError:
        return "DISAGREE"
    if not _has_tsv_data_bytes(b1) or not _has_tsv_data_bytes(b2):
        return "EMPTY"
    if b1 == b2:
        return "EQUAL"
    if b1.startswith(b2) or b2.startswith(b1):
        return "PREFIX"
    try:
        r1, r2 = list(records(p1)), list(records(p2))
    except (OSError, ValueError, csv.Error):
        return "DISAGREE"
    t1 = b"" if b1.endswith(b"\n") else b1[b1.rfind(b"\n") + 1 :]
    t2 = b"" if b2.endswith(b"\n") else b2[b2.rfind(b"\n") + 1 :]
    if not t1 and not t2:
        if not r1 or not r2:
            return "EMPTY"
        return "EQUAL" if r1 == r2 else ("PREFIX" if (r2[: len(r1)] == r1 if len(r1) <= len(r2) else r1[: len(r2)] == r2) else "DISAGREE")
    for sr, st, lr, lt, lb in ((r1, t1, r2, t2, b2), (r2, t2, r1, t1, b1)):
        if not st and sr and (len(sr) < len(lr) or (len(sr) == len(lr) and bool(lt))) and lr[: len(sr)] == sr:
            return "PREFIX"
        if st and len(sr) <= len(lr) and lr[: len(sr)] == sr and 1 + len(sr) < len(ll := lb.splitlines()) and ll[1 + len(sr)].startswith(st):
            return "PREFIX"
    return "DISAGREE"


def _tsv_is_same_or_prefix(p1: Path, p2: Path, *, allow_prefix: bool = False) -> bool:
    rel = _tsv_relation(p1, p2)
    return rel == "EQUAL" or (allow_prefix and rel == "PREFIX")


def _same_campaign_observation(d1: Path, d2: Path) -> bool:
    from .cohorts_agency_batch import _same_campaign_observation as compare
    return compare(d1, d2)
