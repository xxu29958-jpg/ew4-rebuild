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
from collections import Counter, defaultdict
import csv
import hashlib
import json
import math
import os
from pathlib import Path
import re
import statistics
import struct
import sys
import tempfile
from typing import Any, Dict, Iterable, List, Optional, Sequence, Tuple, Union


# ---------------------------------------------------------------------------
# Constants & Canonical Taxonomies
# ---------------------------------------------------------------------------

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


# ---------------------------------------------------------------------------
# Pure-Python Math & Statistics Primitives (Stdlib Only)
# ---------------------------------------------------------------------------

def records(path: Union[Path, str]):
    with Path(path).open(encoding="utf-8-sig", newline="") as stream:
        yield from csv.DictReader(stream, delimiter="\t")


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


# ---------------------------------------------------------------------------
# Core Single-Run Endgame & 9-Dimension Experience Metrics
# ---------------------------------------------------------------------------

def endgame_report(folder: Union[Path, str], window: int = 50) -> Dict[str, Any]:
    folder = Path(folder)
    if window <= 0:
        raise ValueError("The observation window must be positive")
    if not (folder / "final.ew4save").is_file():
        raise ValueError(f"Missing final game save in {folder}")
    steps = int((folder / "steps.txt").read_text(encoding="utf-8-sig").strip())
    played = [int(row["round"]) for row in records(folder / "timing.tsv")]
    if not played:
        raise ValueError(f"No played rounds in {folder}")
    window_rounds = played[-window:]
    first_round, last_round = window_rounds[0], window_rounds[-1]
    seats = {}
    for row in records(folder / "rounds.tsv"):
        seats[int(row["seat"])] = row

    control = {}
    for row in records(folder / "cities.tsv"):
        if not first_round <= int(row["round"]) <= last_round:
            continue
        tile, before, after = (int(row[key]) for key in ("tile", "previous_seat", "new_seat"))
        if tile not in control:
            control[tile] = [before]
        if control[tile][-1] != before:
            raise ValueError(f"Broken city ownership history at hex {tile}, step {row['step']}")
        control[tile].append(after)

    # Backward compatibility: early observations omit both the defeat flag and the remnant ledger.
    # Ownership and unit counts remain observable in those runs.
    final_round = max(int(row["round"]) for row in seats.values())
    if any(int(row["round"]) != final_round for row in seats.values()):
        raise ValueError(f"Incomplete final country snapshot in {folder}")
    without_cities = {seat: row for seat, row in seats.items() if int(row["cities"]) == 0 and int(row["units"]) > 0}
    actions = {seat: Counter() for seat in without_cities}
    if actions:
        for row in records(folder / "commands.tsv"):
            seat = int(row["seat"])
            if seat not in actions or not first_round <= int(row["round"]) <= last_round:
                continue
            kind = row["kind"]
            if kind in ("1", "move") and row["source"] != row["target"]:
                actions[seat]["marches"] += 1
            if kind in ("3", "10", "attack", "steady_attack"):
                actions[seat]["attacks"] += 1
    cityless = []
    for seat, row in sorted(without_cities.items()):
        cityless.append({"country": row["country"], "seat": seat, "units": int(row["units"]),
                        "ports": int(row["ports"]), "gold": int(row["gold"]), "food": int(row["food"]),
                        "marches": actions[seat]["marches"], "attacks": actions[seat]["attacks"]})
    return {
        "observed_steps": steps,
        "first_played_round": first_round, "last_played_round": last_round, "final_snapshot_round": final_round,
        "countries_holding_cities": sum(int(r["cities"]) > 0 for r in seats.values()),
        "surviving_countries": (sum(int(r["defeated"]) == 0 for r in seats.values())
                                if "defeated" in next(iter(seats.values())) else None),
        "city_transfers": sum(len(owners) - 1 for owners in control.values()),
        "distinct_cities_transferred": len(control),
        "cities_with_changed_final_owner": sum(owners[0] != owners[-1] for owners in control.values()),
        "city_history": [{"tile": tile, "owners": owners} for tile, owners in sorted(control.items())],
        "countries_with_troops_but_no_cities": cityless,
    }


def _compute_narrative_metrics(
    folder: Path,
    city_events: Sequence[Dict[str, str]],
    rounds_by_seat_round: Dict[Tuple[int, int], Dict[str, str]],
    *,
    has_cities_tsv: bool = True,
    has_rounds_tsv: bool = True,
) -> Dict[str, Any]:
    """Dim 8 — Historical Immersion & Emergent Narrative (Burgess & Jones 2023 + Lucat & Haahr 2015)."""
    merit_path = folder / "merit-ledger.tsv"
    honors_path = folder / "honors.tsv"
    dip_path = folder / "diplomacy-events.tsv"
    lineage_path = folder / "unit-lineage.tsv"

    telemetry_present = any(p.is_file() for p in (merit_path, honors_path, dip_path, lineage_path))

    merit_rows: List[Dict[str, str]] = list(records(merit_path)) if merit_path.is_file() else []
    honors_rows: List[Dict[str, str]] = list(records(honors_path)) if honors_path.is_file() else []
    dip_rows: List[Dict[str, str]] = list(records(dip_path)) if dip_path.is_file() else []
    lineage_rows: List[Dict[str, str]] = list(records(lineage_path)) if lineage_path.is_file() else []

    # Merit ledger analysis: commander career arcs & force_preserved events
    cmd_merit_count: Dict[Tuple[int, int], int] = Counter()
    cmd_merit_by_id: Dict[int, int] = Counter()
    cmd_merit_kinds: Dict[Tuple[int, int], set[str]] = defaultdict(set)
    force_preserved_events = 0

    for row in merit_rows:
        country = _safe_int(row.get("country", row.get("seat", -1)), -1)
        cmd_id = _safe_int(row.get("commander_id", -1), -1)
        raw_kind = str(row.get("kind", row.get("event_kind", ""))).strip().lower()
        if raw_kind in ("force_preserved", "3"):
            force_preserved_events += 1
        if cmd_id >= 0:
            key = (country, cmd_id)
            cmd_merit_count[key] += 1
            cmd_merit_by_id[cmd_id] += 1
            if raw_kind:
                cmd_merit_kinds[key].add(raw_kind)

    commander_career_arcs: Optional[int] = (
        sum(
            1 for key, cnt in cmd_merit_count.items()
            if cnt >= 3 and len(cmd_merit_kinds[key]) >= 2
        )
        if (merit_path.is_file() or not telemetry_present)
        else None
    )
    force_preserved_out: Optional[int] = (
        force_preserved_events
        if (merit_path.is_file() or not telemetry_present)
        else None
    )

    # Causal arc continuity over honors.tsv
    causal_arc_continuity: Optional[float] = None
    if honors_rows and merit_path.is_file():
        linked_honors = 0
        n_merit = len(merit_rows)
        for h in honors_rows:
            linked = False
            raw_indices = str(h.get("source_merit_indices", "")).strip()
            if raw_indices and raw_indices not in ("none", "None", "[]"):
                parsed_idx = [
                    int(tok)
                    for tok in re.findall(r"-?\d+", raw_indices)
                    if int(tok) >= 0
                ]
                if parsed_idx:
                    if n_merit == 0 or any(idx < n_merit for idx in parsed_idx):
                        linked = True
            if not linked:
                h_country = _safe_int(h.get("country", h.get("seat", -1)), -1)
                h_cmd = _safe_int(h.get("commander_id", -1), -1)
                if h_cmd >= 0:
                    if cmd_merit_count.get((h_country, h_cmd), 0) >= 2 or (
                        h_country < 0 and cmd_merit_by_id.get(h_cmd, 0) >= 2
                    ):
                        linked = True
            if linked:
                linked_honors += 1
        causal_arc_continuity = linked_honors / len(honors_rows)

    # Diplomatic consequence rate within 5 rounds
    diplomatic_consequence_rate: Optional[float] = None
    if dip_rows and has_cities_tsv and has_rounds_tsv:
        city_events_by_seat: Dict[int, List[int]] = defaultdict(list)
        for ce in city_events:
            r_ce = _safe_int(ce.get("round"), 0)
            prev_s = _safe_int(ce.get("previous_seat"), -1)
            new_s = _safe_int(ce.get("new_seat"), -1)
            if prev_s >= 0:
                city_events_by_seat[prev_s].append(r_ce)
            if new_s >= 0:
                city_events_by_seat[new_s].append(r_ce)

        consequential = 0
        for ev in dip_rows:
            r_ev = _safe_int(ev.get("round"), 0)
            actor_a = _safe_int(ev.get("actor_a", ev.get("country_a", ev.get("actor", -1))), -1)
            actor_b = _safe_int(ev.get("actor_b", ev.get("country_b", ev.get("partner", -1))), -1)
            actors = [a for a in (actor_a, actor_b) if a >= 0]
            shifted = False
            for act in actors:
                # 1. Direct city transfer involving actor/partner in [r_ev, r_ev + 5]
                if any(r_ev <= cr <= r_ev + 5 for cr in city_events_by_seat.get(act, ())):
                    shifted = True
                    break
                # 2. City gain/loss or retention stabilization in rounds.tsv within [r_ev, r_ev + 5]
                had_prior_loss = any(
                    _safe_int(rounds_by_seat_round.get((act, rr), {}).get("city_losses"), 0) > 0
                    for rr in range(max(1, r_ev - 3), r_ev + 1)
                )
                post_snaps = [
                    rounds_by_seat_round[(act, rr)]
                    for rr in range(r_ev + 1, r_ev + 6)
                    if (act, rr) in rounds_by_seat_round
                ]
                if any(
                    _safe_int(s.get("city_gains"), 0) > 0 or _safe_int(s.get("city_losses"), 0) > 0
                    for s in post_snaps
                ):
                    shifted = True
                    break
                if had_prior_loss and len(post_snaps) >= 2:
                    held_all = all(
                        _safe_int(s.get("city_losses"), 0) == 0 and _safe_int(s.get("cities"), 0) > 0
                        for s in post_snaps
                    )
                    if held_all:
                        shifted = True
                        break
            if shifted:
                consequential += 1
        diplomatic_consequence_rate = consequential / len(dip_rows)

    # Veteran regiment lineages from unit-lineage.tsv
    veteran_regiment_lineages: Optional[int] = (
        0 if (lineage_path.is_file() or not telemetry_present) else None
    )
    if lineage_rows:
        unit_best: Dict[str, Tuple[int, int]] = {}
        for idx, row in enumerate(lineage_rows):
            uid = str(row.get("unit_identity", row.get("unit_id", row.get("identity", f"row_{idx}")))).strip()
            bf = _safe_int(row.get("battles_fought"), 0)
            cc = _safe_int(row.get("cities_captured"), 0)
            prev_bf, prev_cc = unit_best.get(uid, (0, 0))
            unit_best[uid] = (max(prev_bf, bf), max(prev_cc, cc))
        veteran_regiment_lineages = sum(
            1 for bf, cc in unit_best.values() if bf >= 3 or cc >= 1
        )

    return {
        "narrative_telemetry_present": telemetry_present,
        "causal_arc_continuity": causal_arc_continuity,
        "commander_career_arcs": commander_career_arcs,
        "force_preserved_events": force_preserved_out,
        "diplomatic_consequence_rate": diplomatic_consequence_rate,
        "veteran_regiment_lineages": veteran_regiment_lineages,
    }


def _verified_endgame_player_won(
    folder: Path,
    final_snap_round: Optional[int],
    win_transfers: Optional[int],
) -> Optional[bool]:
    endgame_path = folder / "endgame.json"
    if endgame_path.is_file():
        try:
            eg = json.loads(endgame_path.read_text(encoding="utf-8-sig"))
        except (OSError, ValueError):
            eg = None
        if isinstance(eg, dict) and eg.get("player_won") is not None:
            ok = True
            if final_snap_round is not None and "final_snapshot_round" in eg and eg["final_snapshot_round"] != final_snap_round:
                ok = False
            if win_transfers is not None and "city_transfers" in eg and eg["city_transfers"] != win_transfers:
                ok = False
            steps_p = folder / "steps.txt"
            if steps_p.is_file() and "observed_steps" in eg:
                try:
                    if eg["observed_steps"] != int(steps_p.read_text(encoding="utf-8-sig").strip()):
                        ok = False
                except ValueError:
                    ok = False
            if ok:
                return bool(eg["player_won"])
    if (
        (folder / "final.ew4save").is_file()
        and (folder / "steps.txt").is_file()
        and (folder / "timing.tsv").is_file()
        and (folder / "rounds.tsv").is_file()
        and (folder / "cities.tsv").is_file()
        and (folder / "commands.tsv").is_file()
    ):
        rep = endgame_report(folder)
        if rep.get("player_won") is not None:
            return bool(rep["player_won"])
    return None


def experience_metrics(folder: Union[Path, str], seat: Optional[int] = None) -> Dict[str, Any]:
    folder = Path(folder)
    exp_rows = list(records(folder / "experiment.tsv")) if (folder / "experiment.tsv").is_file() else []
    has_exp_scenario = bool(exp_rows and str(exp_rows[0].get("scenario", "")).strip())
    scenario: Optional[str] = str(exp_rows[0]["scenario"]).strip() if has_exp_scenario else None
    fid_em = _folder_campaign_identity(folder)
    if fid_em.get("sidecar_conflict"):
        raise ValueError(str(fid_em["sidecar_conflict"]))
    if seat is None:
        if fid_em.get("exp_seat") is not None:
            seat = int(fid_em["exp_seat"])
        elif fid_em.get("hint_seat") is not None:
            seat = int(fid_em["hint_seat"])
        else:
            raise ValueError(f"Missing seat argument and experiment.tsv in {folder}")
    else:
        if fid_em.get("exp_seat") is not None and int(seat) != int(fid_em["exp_seat"]):
            raise ValueError(
                f"Requested seat {seat} conflicts with folder experiment.tsv seat {fid_em['exp_seat']} in {folder}"
            )
        if fid_em.get("exp_seat") is None and fid_em.get("ledger_seat") is not None and int(seat) != int(fid_em["ledger_seat"]):
            raise ValueError(
                f"Requested seat {seat} conflicts with telemetry focal seat {fid_em['ledger_seat']} in {folder}"
            )

    has_cities = (folder / "cities.tsv").is_file()
    has_rounds = (folder / "rounds.tsv").is_file()
    has_timing = (folder / "timing.tsv").is_file()
    has_commands = (folder / "commands.tsv").is_file()
    has_tm = (folder / "theater-metrics.tsv").is_file()
    has_any_narrative = any(
        (folder / fn).is_file()
        for fn in ("merit-ledger.tsv", "honors.tsv", "diplomacy-events.tsv", "unit-lineage.tsv")
    )
    if not (has_cities or has_rounds or has_timing or has_commands or has_tm or has_any_narrative):
        raise FileNotFoundError(f"No observation telemetry ledgers found in {folder}")

    timing_rows = list(records(folder / "timing.tsv")) if has_timing else []
    played_rounds = [int(r["round"]) for r in timing_rows]
    played_set = set(played_rounds)

    city_events = list(records(folder / "cities.tsv")) if has_cities else []
    global_city_rounds = [int(r["round"]) for r in city_events]
    seat_capture_round_tiles = {
        (int(r["round"]), int(r["tile"]))
        for r in city_events
        if int(r["new_seat"]) == seat
    }
    vienna_losses: List[int] = []
    if has_cities and scenario is not None:
        vienna_tile = 6811 if "theater" in scenario else 6809
        vienna_losses = [
            int(r["round"])
            for r in city_events
            if int(r["tile"]) == vienna_tile and int(r["previous_seat"]) == 2
        ]

    # Always compute city_transfers_window directly from cities.tsv + timing.tsv (never from cached endgame.json).
    win_transfers: Optional[int] = None
    if has_cities and has_timing and played_rounds:
        w_first, w_last = played_rounds[-50:][0], played_rounds[-50:][-1]
        win_transfers = sum(1 for r in city_events if w_first <= int(r["round"]) <= w_last)

    round_rows = [r for r in records(folder / "rounds.tsv")] if has_rounds else []
    seat_rows = [r for r in round_rows if int(r["seat"]) == seat] if has_rounds else []
    if has_rounds and not seat_rows:
        raise ValueError(f"No round snapshots for seat {seat} in {folder}")
    if not has_timing and has_rounds and round_rows:
        all_r_nums = sorted({int(r["round"]) for r in round_rows})
        played_set = set(all_r_nums[:-1]) if len(all_r_nums) > 1 else set(all_r_nums)

    # Single-pass scan over commands.tsv for existing stats + Dim 2 + Dim 4 + Dim 9
    attack_kinds = {"3", "10", "attack", "steady_attack"}
    move_kinds = {"1", "move"}
    active_by_seat_round: Counter[Tuple[int, int]] = Counter()
    seat_attack_rounds: set[int] = set()
    global_attack_rounds: set[int] = set()
    has_tactical_class = False
    has_context_flags = False
    human_cmds_by_round: Counter[int] = Counter()
    human_total_cmds = 0
    human_high_leverage_cmds = 0
    seat_delegated_cmds = 0

    tactical_schema: Optional[str]
    tactical_entropy: Optional[float]
    dead_tactic_rate: Optional[float]
    tactical_class_counts: Optional[Dict[str, int]]
    tactical_appropriateness: Dict[str, Optional[float]]
    seat_tactical_entropy: Optional[float]
    seat_dead_tactic_rate: Optional[float]

    commands_path = folder / "commands.tsv"
    if has_commands:
        with commands_path.open(encoding="utf-8-sig", newline="") as cmd_stream:
            cmd_reader = csv.DictReader(cmd_stream, delimiter="\t")
            cmd_fields = set(cmd_reader.fieldnames or ())
            has_tactical_class = "tactical_class" in cmd_fields
            has_context_flags = "context_flags" in cmd_fields
            has_delegated_col = "delegated" in cmd_fields

            tactical_counts: Counter[str] = Counter()
            seat_tactical_counts: Counter[str] = Counter()
            file_has_independent_obs = False
            withdraw_total = withdraw_adverse_obs = withdraw_adverse_legacy = 0
            siege_total = siege_fortified_obs = siege_fortified_legacy = 0
            encirc_total = encirc_exposed_obs = encirc_exposed_legacy = 0

            for row in cmd_reader:
                rnd = int(row["round"])
                raw_kind = row["kind"].strip()
                norm_kind = COMMAND_KIND_NORMALIZE.get(raw_kind, raw_kind.lower())
                cmd_seat = int(row["seat"])
                is_stationary_move = raw_kind in move_kinds and row["source"] == row["target"]

                if raw_kind in attack_kinds:
                    global_attack_rounds.add(rnd)
                    if cmd_seat == seat:
                        seat_attack_rounds.add(rnd)

                if norm_kind != "end" and not is_stationary_move:
                    active_by_seat_round[(cmd_seat, rnd)] += 1

                # Dim 2 — Tactical Diversity
                flags = _parse_flag_tokens(row.get("context_flags")) if has_context_flags else set()
                tclass = str(row.get("tactical_class", "")).strip().lower() if has_tactical_class else ""
                if not file_has_independent_obs and ("v6_obs" in flags or any(tok.startswith("obs_") for tok in flags)):
                    file_has_independent_obs = True

                if has_tactical_class:
                    if tclass in TACTICAL_CLASS_SET:
                        tactical_counts[tclass] += 1
                        if cmd_seat == seat:
                            seat_tactical_counts[tclass] += 1
                        if tclass == "fighting_withdrawal":
                            withdraw_total += 1
                            if "obs_low_hp" in flags or "obs_outnumbered" in flags:
                                withdraw_adverse_obs += 1
                            if flags & ADVERSE_CONTEXT_TOKENS:
                                withdraw_adverse_legacy += 1
                        elif tclass == "siege_breach":
                            siege_total += 1
                            if "obs_fortified_site" in flags:
                                siege_fortified_obs += 1
                            if flags & FORTIFIED_CONTEXT_TOKENS:
                                siege_fortified_legacy += 1
                        elif tclass == "encirclement_flank":
                            encirc_total += 1
                            if "obs_geometric_pincer" in flags:
                                encirc_exposed_obs += 1
                            if flags & EXPOSED_CONTEXT_TOKENS:
                                encirc_exposed_legacy += 1
                else:
                    if norm_kind in LEGACY_COARSE_KIND_SET and not is_stationary_move:
                        tactical_counts[norm_kind] += 1
                        if cmd_seat == seat:
                            seat_tactical_counts[norm_kind] += 1

                # Dim 9 — Cognitive / Micro Burden for focal seat
                if cmd_seat == seat and norm_kind != "end" and not is_stationary_move:
                    if has_delegated_col:
                        is_delegated = str(row.get("delegated", "")).strip().lower() in ("1", "true", "yes")
                    else:
                        is_delegated = raw_kind.isdigit()

                    if is_delegated:
                        seat_delegated_cmds += 1
                    else:
                        human_cmds_by_round[rnd] += 1
                        human_total_cmds += 1
                        if has_tactical_class or has_context_flags:
                            is_hl = (
                                tclass in TACTICAL_CLASS_SET
                                or norm_kind in HIGH_LEVERAGE_KINDS
                                or bool(flags & HIGH_LEVERAGE_CONTEXT_TOKENS)
                            )
                        else:
                            tgt_tile = _safe_int(row.get("target"), -1)
                            is_hl = (
                                norm_kind in HIGH_LEVERAGE_KINDS
                                or (norm_kind == "move" and (rnd, tgt_tile) in seat_capture_round_tiles)
                            )
                        if is_hl:
                            human_high_leverage_cmds += 1

            withdraw_adverse = withdraw_adverse_obs if file_has_independent_obs else withdraw_adverse_legacy
            siege_fortified = siege_fortified_obs if file_has_independent_obs else siege_fortified_legacy
            encirc_exposed = encirc_exposed_obs if file_has_independent_obs else encirc_exposed_legacy

        if has_tactical_class:
            tactical_schema = "wave4"
            tactical_class_counts = {c: int(tactical_counts.get(c, 0)) for c in TACTICAL_CLASSES}
            seat_tclass_counts = {c: int(seat_tactical_counts.get(c, 0)) for c in TACTICAL_CLASSES}
            k_classes = len(TACTICAL_CLASSES)
            w_rate = (withdraw_adverse / withdraw_total) if withdraw_total > 0 else None
            s_rate = (siege_fortified / siege_total) if siege_total > 0 else None
            e_rate = (encirc_exposed / encirc_total) if encirc_total > 0 else None
            valid_app = [r for r in (w_rate, s_rate, e_rate) if r is not None]
            tactical_appropriateness = {
                "withdrawal_adverse_rate": w_rate,
                "siege_fortified_rate": s_rate,
                "encirclement_exposed_rate": e_rate,
                "overall_appropriateness": (sum(valid_app) / len(valid_app)) if valid_app else None,
            }
        else:
            tactical_schema = "legacy"
            tactical_class_counts = {c: int(tactical_counts.get(c, 0)) for c in LEGACY_COARSE_KINDS}
            seat_tclass_counts = {c: int(seat_tactical_counts.get(c, 0)) for c in LEGACY_COARSE_KINDS}
            k_classes = len(LEGACY_COARSE_KINDS)
            tactical_appropriateness = {
                "withdrawal_adverse_rate": None,
                "siege_fortified_rate": None,
                "encirclement_exposed_rate": None,
                "overall_appropriateness": None,
            }

        tot_tac = sum(tactical_class_counts.values())
        tactical_entropy = normalized_shannon_entropy(tactical_class_counts, k_classes)
        dead_tactic_rate = (
            sum(1 for v in tactical_class_counts.values() if (v / tot_tac) < 0.01) / k_classes
            if tot_tac > 0
            else 1.0
        )
        tot_seat_tac = sum(seat_tclass_counts.values())
        seat_tactical_entropy = normalized_shannon_entropy(seat_tclass_counts, k_classes)
        seat_dead_tactic_rate = (
            sum(1 for v in seat_tclass_counts.values() if (v / tot_seat_tac) < 0.01) / k_classes
            if tot_seat_tac > 0
            else 1.0
        )
    else:
        tactical_schema = None
        tactical_class_counts = None
        tactical_appropriateness = {
            "withdrawal_adverse_rate": None,
            "siege_fortified_rate": None,
            "encirclement_exposed_rate": None,
            "overall_appropriateness": None,
        }
        tactical_entropy = None
        dead_tactic_rate = None
        seat_tactical_entropy = None
        seat_dead_tactic_rate = None

    rounds_by_seat_round: Dict[Tuple[int, int], Dict[str, str]] = {}
    longest: Optional[int] = None
    cityless_countries_count: Optional[int] = None
    first_effective_contact: Optional[int] = None
    first_seat_contact: Optional[int] = None
    idle_non_prep_out: Optional[int] = None
    idle_non_prep_ratio: Optional[float] = None
    all_belligerent_idle_ratio: Optional[float] = None
    lead_changes_per_30r: Optional[float] = None
    global_lead_changes_per_30r: Optional[float] = None
    eventual_winner: Optional[int] = None
    ludii_drama: Optional[float] = None
    max_comeback_deficit: Optional[float] = None
    swing_volatility: Optional[float] = None
    surge_territorial_coupling: Optional[float] = None
    alive_seat_rounds: List[int] = []
    initial_cities: Optional[int] = None
    final_cities: Optional[int] = None
    seat_city_gains: Optional[int] = None
    seat_city_losses: Optional[int] = None
    seat_units_created: Optional[int] = None
    seat_units_removed: Optional[int] = None
    final_gold: Optional[int] = None
    final_industry: Optional[int] = None
    final_food: Optional[int] = None

    if has_rounds:
        exchanges: Dict[int, int] = {}
        power_by_round: Dict[int, Dict[int, float]] = defaultdict(dict)
        combat_agg_by_round: Dict[int, List[int]] = defaultdict(lambda: [0, 0, 0, 0])
        seats_snap: Dict[int, Dict[str, str]] = {}

        for row in round_rows:
            rnd = int(row["round"])
            c_seat = int(row["seat"])
            seats_snap[c_seat] = row
            rounds_by_seat_round[(c_seat, rnd)] = row
            c_losses = int(row["city_losses"])
            exchanges[rnd] = exchanges.get(rnd, 0) + c_losses
            power_by_round[rnd][c_seat] = _power_index(int(row["cities"]), int(row["strength"]))
            agg = combat_agg_by_round[rnd]
            agg[0] += int(row["kills"])
            agg[1] += int(row["units_removed"])
            agg[2] += int(row["city_gains"])
            agg[3] += c_losses

        final_snap_round = max(int(r["round"]) for r in seats_snap.values()) if seats_snap else None
        cityless_countries_count = sum(
            1 for r_k in seats_snap.values() if int(r_k["cities"]) == 0 and int(r_k["units"]) > 0
        )
        player_won = _verified_endgame_player_won(folder, final_snap_round, win_transfers)

        l_streak = cur_streak = 0
        for rnd in sorted(exchanges)[1:]:
            cur_streak = 0 if exchanges[rnd] else cur_streak + 1
            l_streak = max(l_streak, cur_streak)
        longest = l_streak

        if has_commands:
            seat_contact_rounds = set(seat_attack_rounds)
            for row in seat_rows:
                rnd = int(row["round"])
                if int(row["city_gains"]) > 0 or int(row["city_losses"]) > 0 or int(row["kills"]) > 0:
                    seat_contact_rounds.add(rnd)
            first_seat_contact = min(seat_contact_rounds) if seat_contact_rounds else None
            if has_cities:
                global_contact_candidates = set(global_attack_rounds) | set(global_city_rounds)
                first_effective_contact = min(global_contact_candidates) if global_contact_candidates else None

        sorted_snap_rounds = sorted(power_by_round.keys())
        final_snap_power = power_by_round[sorted_snap_rounds[-1]]
        if player_won is True:
            eventual_winner = seat
        else:
            eventual_winner = max(final_snap_power.items(), key=lambda kv: (kv[1], -kv[0]))[0]

        delta_focal: List[float] = []
        delta_winner: List[float] = []
        for rnd in sorted_snap_rounds:
            ps = power_by_round[rnd]
            pf = ps.get(seat, 0.0)
            other_active = [v for k, v in ps.items() if k != seat and v > 0.0]
            if not other_active:
                other_ref = max((v for k, v in ps.items() if k != seat), default=0.0)
            elif len(other_active) == 1:
                other_ref = other_active[0]
            else:
                other_ref = sum(other_active) / len(other_active)
            denom_f = pf + other_ref
            delta_focal.append((pf - other_ref) / denom_f if denom_f > 1e-9 else 0.0)

            pw = ps.get(eventual_winner, 0.0)
            rival_w = max((v for k, v in ps.items() if k != eventual_winner), default=0.0)
            denom_w = pw + rival_w
            delta_winner.append((pw - rival_w) / denom_w if denom_w > 1e-9 else 0.0)

        n_played = max(1, len(played_rounds)) if has_timing else max(1, len(sorted_snap_rounds) - 1)
        lead_changes_per_30r = _count_sign_flips(delta_focal, 0.01) * (30.0 / n_played)
        global_lead_changes_per_30r = _count_sign_flips(delta_winner, 0.01) * (30.0 / n_played)

        deficit_rounds = [-d for d in delta_winner if d < -1e-9]
        ludii_drama = (sum(math.sqrt(x) for x in deficit_rounds) / len(deficit_rounds)) if deficit_rounds else 0.0
        max_comeback_deficit = max(deficit_rounds) if deficit_rounds else 0.0

        focal_diffs = [b - a for a, b in zip(delta_focal, delta_focal[1:])]
        swing_volatility = statistics.stdev(focal_diffs) if len(focal_diffs) >= 2 else 0.0

        combat_intensity_series: List[float] = []
        city_transfer_series: List[float] = []
        for idx in range(1, len(sorted_snap_rounds)):
            prev_agg = combat_agg_by_round[sorted_snap_rounds[idx - 1]]
            cur_agg = combat_agg_by_round[sorted_snap_rounds[idx]]
            kills_delta = max(0, cur_agg[0] - prev_agg[0])
            combat_intensity_series.append(float(kills_delta + cur_agg[1]))
            city_transfer_series.append(float(cur_agg[2] + cur_agg[3]))

        if len(city_transfer_series) >= 3:
            transfers_2r = [
                city_transfer_series[i] + city_transfer_series[i + 1]
                for i in range(len(city_transfer_series) - 1)
            ]
            surge_territorial_coupling = pearson_r(combat_intensity_series[:-1], transfers_2r)
        elif len(city_transfer_series) >= 2:
            surge_territorial_coupling = pearson_r(combat_intensity_series, city_transfer_series)
        else:
            surge_territorial_coupling = 0.0

        seat_by_round = {int(r["round"]): r for r in seat_rows}
        eval_round_seq = played_rounds if has_timing else sorted(played_set)
        idle_non_prep = 0
        for rnd in eval_round_seq:
            snap = seat_by_round.get(rnd)
            if not snap or int(snap.get("defeated", 0)) != 0:
                continue
            if int(snap["units"]) == 0 and int(snap["cities"]) == 0:
                continue
            alive_seat_rounds.append(rnd)
            if has_commands and active_by_seat_round.get((seat, rnd), 0) == 0 and int(snap["mission"]) not in (1, 2):
                idle_non_prep += 1
        if has_commands and has_timing:
            idle_non_prep_out = idle_non_prep
            idle_non_prep_ratio = idle_non_prep / max(1, len(alive_seat_rounds))
            all_surviving_cr = 0
            all_idle_cr = 0
            for (c_seat, rnd), snap in rounds_by_seat_round.items():
                if rnd not in played_set:
                    continue
                if int(snap.get("defeated", 0)) != 0:
                    continue
                if int(snap["units"]) == 0 and int(snap["cities"]) == 0:
                    continue
                all_surviving_cr += 1
                if active_by_seat_round.get((c_seat, rnd), 0) == 0 and int(snap["mission"]) not in (1, 2):
                    all_idle_cr += 1
            all_belligerent_idle_ratio = all_idle_cr / max(1, all_surviving_cr)

        final = seat_rows[-1]
        initial_cities = int(seat_rows[0]["cities"])
        final_cities = int(final["cities"])
        seat_city_gains = sum(int(r["city_gains"]) for r in seat_rows)
        seat_city_losses = sum(int(r["city_losses"]) for r in seat_rows)
        seat_units_created = sum(int(r["units_created"]) for r in seat_rows)
        seat_units_removed = sum(int(r["units_removed"]) for r in seat_rows)
        final_gold = int(final["gold"])
        final_industry = int(final["industry"])
        final_food = int(final["food"])

    early_rounds = sum(1 for r in played_rounds if 1 <= r <= 10)
    mid_rounds = sum(1 for r in played_rounds if 11 <= r <= 25)
    late_rounds = sum(1 for r in played_rounds if r >= 26)
    early_mid_late_transfer_rates: Optional[Dict[str, float]]
    late_choke_ratio: Optional[float]
    decisive_breakthrough_rate: Optional[float]
    if has_cities and has_timing:
        early_x = mid_x = late_x = 0
        full_city_control: Dict[int, List[int]] = {}
        for ce in city_events:
            r_ce = int(ce["round"])
            if 1 <= r_ce <= 10:
                early_x += 1
            elif 11 <= r_ce <= 25:
                mid_x += 1
            elif r_ce >= 26:
                late_x += 1
            tile = int(ce["tile"])
            prev_s = int(ce["previous_seat"])
            new_s = int(ce["new_seat"])
            if tile not in full_city_control:
                full_city_control[tile] = [prev_s]
            full_city_control[tile].append(new_s)

        early_rate = early_x / early_rounds if early_rounds > 0 else 0.0
        mid_rate = mid_x / mid_rounds if mid_rounds > 0 else 0.0
        late_rate = late_x / late_rounds if late_rounds > 0 else 0.0
        early_mid_late_transfer_rates = {
            "early_r1_10": early_rate,
            "mid_r11_25": mid_rate,
            "late_r26_plus": late_rate,
        }
        late_choke_ratio = (
            (late_rate / max(0.05, early_rate)) if late_rounds > 0 else None
        )
        total_city_transfers = len(city_events)
        unique_cities_changed = sum(1 for owners in full_city_control.values() if owners[0] != owners[-1])
        decisive_breakthrough_rate = (
            (unique_cities_changed / max(1, total_city_transfers))
            if total_city_transfers > 0
            else 0.0
        )
    else:
        early_mid_late_transfer_rates = None
        late_choke_ratio = None
        decisive_breakthrough_rate = None

    # Theater metrics + Dim 9 delegation offload
    theater_path = folder / "theater-metrics.tsv"
    opening_doctrine = ""
    directive_rounds: Optional[int] = 0 if (has_tm and (has_timing or has_rounds)) else None
    reserve_assignment_rounds: Optional[int] = 0 if (has_tm and (has_timing or has_rounds)) else None
    support_grant_rounds: Optional[int] = 0 if (has_tm and (has_timing or has_rounds)) else None
    honors_count = dip_events = 0
    delegation_offload_ratio: Optional[float]
    delegation_source = "commands_fallback"

    if has_tm:
        with theater_path.open(encoding="utf-8-sig", newline="") as t_stream:
            t_reader = csv.DictReader(t_stream, delimiter="\t")
            t_fields = set(t_reader.fieldnames or ())
            t_rows = [r for r in t_reader if int(r["seat"]) == seat]
        if t_rows:
            opening_doctrine = t_rows[0]["doctrine"]
            played_t = [r for r in t_rows if int(r["round"]) in played_set] if (has_timing or has_rounds) else t_rows
            if has_timing or has_rounds:
                directive_rounds = sum(1 for r in played_t if int(r["directive_count"]) > 0)
                reserve_assignment_rounds = sum(1 for r in played_t if int(r["assigned_reserves"]) > 0)
                support_grant_rounds = sum(
                    1 for r in played_t if int(r["support_money"]) > 0 or int(r["support_industry"]) > 0
                )
            honors_count = max(int(r["honors_count"]) for r in t_rows)
            dip_events = max(int(r["diplomatic_events"]) for r in t_rows)
            if "player_sector_units" in t_fields and "delegated_units" in t_fields and (has_timing or has_rounds):
                sum_player_u = sum(_safe_int(r.get("player_sector_units"), 0) for r in played_t)
                sum_del_u = sum(_safe_int(r.get("delegated_units"), 0) for r in played_t)
                delegation_offload_ratio = (
                    (sum_del_u / max(1, sum_player_u + sum_del_u))
                    if (sum_player_u + sum_del_u) > 0
                    else 0.0
                )
                delegation_source = "theater_metrics"
            elif has_commands:
                delegation_offload_ratio = (
                    (seat_delegated_cmds / max(1, human_total_cmds + seat_delegated_cmds))
                    if (human_total_cmds + seat_delegated_cmds) > 0
                    else 0.0
                )
            else:
                delegation_offload_ratio = None
        elif has_commands:
            delegation_offload_ratio = (
                (seat_delegated_cmds / max(1, human_total_cmds + seat_delegated_cmds))
                if (human_total_cmds + seat_delegated_cmds) > 0
                else 0.0
            )
        else:
            delegation_offload_ratio = None
    elif has_commands:
        delegation_offload_ratio = (
            (seat_delegated_cmds / max(1, human_total_cmds + seat_delegated_cmds))
            if (human_total_cmds + seat_delegated_cmds) > 0
            else 0.0
        )
    else:
        delegation_offload_ratio = None

    if has_rounds and has_commands and has_timing:
        apt_series = [human_cmds_by_round.get(rnd, 0) for rnd in alive_seat_rounds]
        human_apt_median: Optional[float] = float(statistics.median(apt_series)) if apt_series else 0.0
        human_apt_p95: Optional[float] = float(_percentile(apt_series, 95)) if apt_series else 0.0
    else:
        human_apt_median = None
        human_apt_p95 = None

    high_leverage_decision_ratio: Optional[float] = (
        None
        if (not has_commands or (not has_cities and not (has_tactical_class or has_context_flags)))
        else (
            (human_high_leverage_cmds / max(1, human_total_cmds))
            if human_total_cmds > 0
            else 0.0
        )
    )

    # Dim 8 — Historical Immersion / Emergent Narrative
    narrative = _compute_narrative_metrics(
        folder, city_events, rounds_by_seat_round, has_cities_tsv=has_cities, has_rounds_tsv=has_rounds
    )

    plan_p95 = [int(r["planning_p95_us"]) for r in timing_rows]
    settle_p95 = [int(r["settle_p95_us"]) for r in timing_rows]
    elapsed_ms = [int(r["elapsed_ms"]) for r in timing_rows]

    return {
        "precision_mode": "float64_unrounded",
        "observation_dir": str(folder),
        # --- Preserved original keys (100% backward compatible) ---
        "scenario": scenario,
        "seat": seat,
        "played_rounds": len(played_rounds) if has_timing else None,
        "first_effective_contact_round": first_effective_contact,
        "first_seat_contact_round": first_seat_contact,
        "idle_non_prep_rounds": idle_non_prep_out,
        "opening_doctrine": opening_doctrine or None,
        "directive_rounds": directive_rounds,
        "reserve_assignment_rounds": reserve_assignment_rounds,
        "support_grant_rounds": support_grant_rounds,
        "honors_count": honors_count if has_tm else None,
        "diplomatic_event_count": dip_events if has_tm else None,
        "initial_cities": initial_cities,
        "final_cities": final_cities,
        "seat_city_gains": seat_city_gains,
        "seat_city_losses": seat_city_losses,
        "seat_units_created": seat_units_created,
        "seat_units_removed": seat_units_removed,
        "final_gold": final_gold,
        "final_industry": final_industry,
        "final_food": final_food,
        "vienna_first_loss_round": (min(vienna_losses) if vienna_losses else None) if (has_cities and scenario is not None) else None,
        "city_transfers_window": win_transfers,
        "longest_rounds_without_city_loss": longest,
        "cityless_countries_count": cityless_countries_count,
        "planning_p95_us_median": (int(statistics.median(plan_p95)) if plan_p95 else 0) if has_timing else None,
        "planning_p95_us_max": (max(plan_p95) if plan_p95 else 0) if has_timing else None,
        "settle_p95_us_median": (int(statistics.median(settle_p95)) if settle_p95 else 0) if has_timing else None,
        "round_elapsed_ms_median": (int(statistics.median(elapsed_ms)) if elapsed_ms else 0) if has_timing else None,
        "round_elapsed_ms_p95": _percentile(elapsed_ms, 95) if has_timing else None,
        # --- Dim 2: Tactical Diversity ---
        "tactical_schema": tactical_schema,
        "tactical_entropy": tactical_entropy,
        "dead_tactic_rate": dead_tactic_rate,
        "tactical_class_counts": tactical_class_counts,
        "tactical_appropriateness": tactical_appropriateness,
        "seat_tactical_entropy": seat_tactical_entropy,
        "seat_dead_tactic_rate": seat_dead_tactic_rate,
        # --- Dim 3: Battle Tension / Drama ---
        "lead_changes_per_30r": lead_changes_per_30r,
        "global_lead_changes_per_30r": global_lead_changes_per_30r,
        "eventual_winner_seat": eventual_winner,
        "ludii_drama": ludii_drama,
        "max_comeback_deficit": max_comeback_deficit,
        "swing_volatility": swing_volatility,
        "surge_territorial_coupling": surge_territorial_coupling,
        # --- Dim 4: War Pacing ---
        "idle_non_prep_ratio": idle_non_prep_ratio,
        "all_belligerent_idle_ratio": all_belligerent_idle_ratio,
        "early_mid_late_transfer_rates": early_mid_late_transfer_rates,
        "late_choke_ratio": late_choke_ratio,
        "decisive_breakthrough_rate": decisive_breakthrough_rate,
        # --- Dim 8: Historical Immersion / Emergent Narrative ---
        **narrative,
        # --- Dim 9: Cognitive / Micro Burden ---
        "delegation_offload_ratio": delegation_offload_ratio,
        "delegation_source": delegation_source,
        "human_apt_median": human_apt_median,
        "human_apt_p95": human_apt_p95,
        "high_leverage_decision_ratio": high_leverage_decision_ratio,
    }


# ---------------------------------------------------------------------------
# Multi-Run Batch Aggregators (Dims 1, 5, 6, 7)
# ---------------------------------------------------------------------------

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
    save_seed = _recover_seed_from_initial_save(folder / "initial.ew4save")
    tm_seat: Optional[int] = None
    r1doc_sig: Optional[str] = None
    tm_p = folder / "theater-metrics.tsv"
    if tm_p.is_file():
        tm_all = list(records(tm_p))
        psu_seats = sorted(
            {
                int(r["seat"])
                for r in tm_all
                if "seat" in r and _safe_int(r.get("player_sector_units"), 0) > 0
            }
        )
        if len(psu_seats) == 1:
            tm_seat = psu_seats[0]
        r1_docs = sorted(
            (int(r["seat"]), str(r.get("doctrine", "")).strip())
            for r in tm_all
            if _safe_int(r.get("round"), 0) == 1 and "seat" in r
        )
        if len(r1_docs) == 32:
            sig = hashlib.sha256(
                "|".join(f"{s}:{d}" for s, d in r1_docs).encode("utf-8")
            ).hexdigest()[:12]
            r1doc_sig = f"r1doc:{sig}"
    cmd_seat: Optional[int] = None
    cmd_p = folder / "commands.tsv"
    if cmd_p.is_file():
        with cmd_p.open(encoding="utf-8-sig", newline="") as cs_h:
            cr_h = csv.DictReader(cs_h, delimiter="\t")
            if cr_h.fieldnames and "delegated" in cr_h.fieldnames and "seat" in cr_h.fieldnames:
                nd_seats = sorted(
                    {
                        int(r["seat"])
                        for r in cr_h
                        if str(r.get("delegated", "")).strip().lower() in ("0", "false", "no")
                    }
                )
                if len(nd_seats) == 1:
                    cmd_seat = nd_seats[0]
    witness_conflict: Optional[str] = None
    if tm_seat is not None and cmd_seat is not None and tm_seat != cmd_seat:
        witness_conflict = f"theater-metrics focal seat {tm_seat} != commands focal seat {cmd_seat} in {folder}"
    ledger_seat = tm_seat if tm_seat is not None else cmd_seat
    return {
        "save_seed": save_seed,
        "tm_seat": tm_seat,
        "cmd_seat": cmd_seat,
        "ledger_seat": ledger_seat,
        "r1doc_sig": r1doc_sig,
        "witness_conflict": witness_conflict,
    }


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
    if exp_path.is_file():
        exp_rows = list(records(exp_path))
        if exp_rows:
            if exp_rows[0].get("seed") not in (None, ""):
                out_id["exp_seed"] = str(exp_rows[0]["seed"]).strip()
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
    if exp_seed is not None and wit["save_seed"] is not None and str(exp_seed) != str(wit["save_seed"]):
        conflict_reasons.append(
            f"experiment.tsv seed {exp_seed} != initial.ew4save seed {wit['save_seed']} in {folder}"
        )
    if exp_seat is not None and wit["ledger_seat"] is not None and int(exp_seat) != int(wit["ledger_seat"]):
        conflict_reasons.append(
            f"experiment.tsv seat {exp_seat} != telemetry focal seat {wit['ledger_seat']} in {folder}"
        )
    if conflict_reasons:
        out_id["sidecar_conflict"] = "; ".join(conflict_reasons)
        out_id["hint_seed"] = (
            wit["save_seed"]
            if wit["save_seed"] is not None
            else (wit["r1doc_sig"] if wit["r1doc_sig"] is not None else hint_seed_fb)
        )
        out_id["hint_seat"] = wit["ledger_seat"] if wit["ledger_seat"] is not None else hint_seat_fb
    else:
        out_id["hint_seed"] = exp_seed if exp_seed is not None else hint_seed_fb
        out_id["hint_seat"] = exp_seat if exp_seat is not None else hint_seat_fb
    init_save = folder / "initial.ew4save"
    if init_save.is_file():
        out_id["initial_save_sha256"] = hashlib.sha256(init_save.read_bytes()).hexdigest()
    return out_id


def _extract_campaign_record(
    case_input: Union[Path, str, Dict[str, Any]],
    seat: Optional[int] = None,
) -> Dict[str, Any]:
    """Compute unified composite campaign score U_i(T_k, s) and trajectory stats."""
    if isinstance(case_input, dict):
        has_explicit_seat = "seat" in case_input and case_input["seat"] is not None
        has_explicit_seed = "seed" in case_input and case_input["seed"] is not None
        s_id = int(case_input["seat"]) if has_explicit_seat else (seat if seat is not None else 0)
        seed = str(case_input["seed"]).strip() if has_explicit_seed else "unknown"
        pbr_raw = case_input.get("power_by_round")
        power_curve = [float(x) for x in case_input.get("power_curve", [])]
        power_by_round: Optional[Dict[int, float]] = None
        has_round_identity = False
        rec_folder = case_input.get("folder")
        folder_id: Dict[str, Any] = {}
        if isinstance(rec_folder, str) and Path(rec_folder).is_dir():
            folder_id = _folder_campaign_identity(Path(rec_folder))
        if isinstance(pbr_raw, dict) and pbr_raw:
            power_by_round = {int(k): float(v) for k, v in pbr_raw.items()}
            has_round_identity = True
        elif (
            isinstance(case_input.get("rounds"), list)
            and len(case_input["rounds"]) == len(power_curve)
            and len(power_curve) > 0
        ):
            power_by_round = {int(r): float(v) for r, v in zip(case_input["rounds"], power_curve)}
            has_round_identity = True
        else:
            if isinstance(rec_folder, str) and (Path(rec_folder) / "rounds.tsv").is_file():
                rebuilt = _extract_campaign_record(Path(rec_folder), seat=s_id if has_explicit_seat else seat)
                if has_explicit_seed and seed != str(rebuilt["seed"]).strip():
                    rebuilt["_identity_mismatch"] = f"declared seed {seed} != folder seed {rebuilt['seed']}"
                if has_explicit_seat and rebuilt.get("_exp_seat") is not None and s_id != int(rebuilt["_exp_seat"]):
                    rebuilt["_identity_mismatch"] = f"declared seat {s_id} != folder seat {rebuilt['_exp_seat']}"
                if "score" in case_input and case_input["score"] is not None:
                    # Only keep caller override if it differs materially from rounded folder score
                    if abs(float(case_input["score"]) - round(rebuilt["score"], 4)) > 1e-4:
                        rebuilt["score"] = float(case_input["score"])
                return rebuilt
        if not has_explicit_seed and folder_id.get("exp_seed"):
            seed = str(folder_id["exp_seed"])
        id_mismatch: Optional[str] = None
        if folder_id.get("sidecar_conflict"):
            id_mismatch = str(folder_id["sidecar_conflict"])
        elif isinstance(rec_folder, str) and Path(rec_folder).is_dir() and (
            folder_id.get("exp_seed") is None or folder_id.get("exp_seat") is None
        ):
            id_mismatch = f"missing experiment.tsv campaign identity in {rec_folder}"
        elif has_explicit_seed and folder_id.get("exp_seed") and seed != str(folder_id["exp_seed"]):
            id_mismatch = f"declared seed {seed} != folder seed {folder_id['exp_seed']}"
        elif has_explicit_seat and folder_id.get("exp_seat") is not None and s_id != int(folder_id["exp_seat"]):
            id_mismatch = f"declared seat {s_id} != folder seat {folder_id['exp_seat']}"
        if "score" in case_input and case_input["score"] is not None:
            score = float(case_input["score"])
            init_c = _safe_int(case_input.get("initial_cities"), 0)
            fin_c = _safe_int(case_input.get("final_cities"), init_c)
            init_str = _safe_int(case_input.get("initial_strength"), 0)
            fin_str = _safe_int(case_input.get("final_strength"), init_str)
            won = case_input.get("player_won")
            defeated = bool(case_input.get("defeated", False))
            out_rec = {
                "seat": s_id,
                "seed": seed,
                "score": score,
                "initial_cities": init_c,
                "final_cities": fin_c,
                "initial_strength": init_str,
                "final_strength": fin_str,
                "player_won": won,
                "survived": not defeated and (fin_c > 0 or fin_str > 0),
                "power_curve": power_curve,
                "power_by_round": power_by_round,
                "has_round_identity": has_round_identity,
                "_exp_seed": folder_id.get("exp_seed"),
                "_exp_seat": folder_id.get("exp_seat"),
                "_r1doc_sig": folder_id.get("r1doc_sig"),
                "_initial_save_sha256": folder_id.get("initial_save_sha256"),
                "_identity_mismatch": id_mismatch,
            }
            if isinstance(rec_folder, str):
                out_rec["folder"] = rec_folder
            return out_rec
        init_c = _safe_int(case_input.get("initial_cities"), 0)
        fin_c = _safe_int(case_input.get("final_cities"), init_c)
        init_str = _safe_int(case_input.get("initial_strength"), 0)
        fin_str = _safe_int(case_input.get("final_strength"), init_str)
        fin_gold = _safe_int(case_input.get("final_gold"), 0)
        fin_ind = _safe_int(case_input.get("final_industry"), 0)
        won = case_input.get("player_won")
        defeated = bool(case_input.get("defeated", False))
        outcome_bonus = 1000.0 if won is True else (-500.0 if (won is False or defeated) else 0.0)
        score = (
            100.0 * (fin_c - init_c)
            + 0.15 * (fin_str - init_str)
            + 0.05 * (fin_gold + fin_ind)
            + outcome_bonus
        )
        out_rec2 = {
            "seat": s_id,
            "seed": seed,
            "score": score,
            "initial_cities": init_c,
            "final_cities": fin_c,
            "initial_strength": init_str,
            "final_strength": fin_str,
            "player_won": won,
            "survived": not defeated and (fin_c > 0 or fin_str > 0),
            "power_curve": power_curve,
            "power_by_round": power_by_round,
            "has_round_identity": has_round_identity,
            "_exp_seed": folder_id.get("exp_seed"),
            "_exp_seat": folder_id.get("exp_seat"),
            "_r1doc_sig": folder_id.get("r1doc_sig"),
            "_initial_save_sha256": folder_id.get("initial_save_sha256"),
            "_identity_mismatch": id_mismatch,
        }
        if isinstance(rec_folder, str):
            out_rec2["folder"] = rec_folder
        return out_rec2

    folder = Path(case_input)
    folder_id = _folder_campaign_identity(folder)
    exp_seed = folder_id.get("exp_seed")
    exp_seat = folder_id.get("exp_seat")
    hint_seed = folder_id.get("hint_seed")
    hint_seat = folder_id.get("hint_seat")
    s_id = seat if seat is not None else (int(hint_seat) if hint_seat is not None else 0)
    seed = str(hint_seed) if hint_seed is not None else folder.name
    raw_id_mismatch: Optional[str] = None
    if folder_id.get("sidecar_conflict"):
        raw_id_mismatch = str(folder_id["sidecar_conflict"])
    elif exp_seed is None or exp_seat is None:
        raw_id_mismatch = f"missing experiment.tsv campaign identity in {folder}"
    elif seat is not None and int(seat) != int(exp_seat):
        raw_id_mismatch = f"requested seat {seat} != folder seat {exp_seat}"

    rounds_tsv = folder / "rounds.tsv"
    if not rounds_tsv.is_file():
        return {
            "seat": s_id,
            "seed": seed,
            "folder": str(folder),
            "score": 0.0,
            "initial_cities": 0,
            "final_cities": 0,
            "initial_strength": 0,
            "final_strength": 0,
            "player_won": None,
            "survived": False,
            "rounds": [],
            "power_curve": [],
            "power_by_round": None,
            "has_round_identity": False,
            "_missing_rounds_tsv": True,
            "_exp_seed": exp_seed,
            "_exp_seat": exp_seat,
            "_r1doc_sig": folder_id.get("r1doc_sig"),
            "_initial_save_sha256": folder_id.get("initial_save_sha256"),
            "_identity_mismatch": raw_id_mismatch,
        }

    seat_rows = [r for r in records(rounds_tsv) if int(r["seat"]) == s_id]
    if not seat_rows:
        raise ValueError(f"No rounds.tsv snapshots for seat {s_id} in {folder}")

    first, final = seat_rows[0], seat_rows[-1]
    init_c, fin_c = int(first["cities"]), int(final["cities"])
    init_str, fin_str = int(first["strength"]), int(final["strength"])
    fin_gold, fin_ind = int(final["gold"]), int(final["industry"])
    defeated = _safe_int(final.get("defeated"), 0) != 0 or (fin_c == 0 and fin_str == 0)

    win_t_rec: Optional[int] = None
    if (folder / "cities.tsv").is_file() and (folder / "timing.tsv").is_file():
        t_pl = [int(r["round"]) for r in records(folder / "timing.tsv")]
        if t_pl:
            wf, wl = t_pl[-50:][0], t_pl[-50:][-1]
            win_t_rec = sum(1 for r in records(folder / "cities.tsv") if wf <= int(r["round"]) <= wl)
    won = _verified_endgame_player_won(folder, int(final["round"]), win_t_rec)

    outcome_bonus = 1000.0 if won is True else (-500.0 if (won is False or defeated) else 0.0)
    score = (
        100.0 * (fin_c - init_c)
        + 0.15 * (fin_str - init_str)
        + 0.05 * (fin_gold + fin_ind)
        + outcome_bonus
    )
    power_by_round = {int(r["round"]): _power_index(int(r["cities"]), int(r["strength"])) for r in seat_rows}
    ordered_rounds = sorted(power_by_round.keys())
    power_curve = [power_by_round[r] for r in ordered_rounds]
    return {
        "seat": s_id,
        "seed": seed,
        "folder": str(folder),
        "score": score,
        "initial_cities": init_c,
        "final_cities": fin_c,
        "initial_strength": init_str,
        "final_strength": fin_str,
        "player_won": won,
        "survived": not defeated,
        "rounds": ordered_rounds,
        "power_curve": power_curve,
        "power_by_round": power_by_round,
        "has_round_identity": True,
        "_exp_seed": exp_seed,
        "_exp_seat": exp_seat,
        "_r1doc_sig": folder_id.get("r1doc_sig"),
        "_initial_save_sha256": folder_id.get("initial_save_sha256"),
        "_identity_mismatch": raw_id_mismatch,
    }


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


def compute_skill_trace(
    tier_runs: Sequence[Union[Tuple[int, str, Sequence[Any]], Dict[str, Any]]],
    seat: Optional[int] = None,
    expected_seeds: Any = None,
    extra_cohort_error: Optional[str] = None,
) -> Dict[str, Any]:
    """Dim 1 — Ludii Skill Trace across ordered capability tiers on matched seeds."""
    normalized_tiers: List[Tuple[int, str, Sequence[Any], Optional[int]]] = []
    for entry in tier_runs:
        if isinstance(entry, dict):
            t_seat = entry.get("seat", seat) if ("seat" in entry and entry["seat"] is not None) else seat
            normalized_tiers.append(
                (int(entry["tier_idx"]), str(entry["tier_name"]), entry["case_dirs"], t_seat)
            )
        else:
            t_idx, t_name, c_dirs = entry
            normalized_tiers.append((int(t_idx), str(t_name), c_dirs, seat))
    normalized_tiers.sort(key=lambda item: item[0])
    if len(normalized_tiers) < 2:
        raise ValueError("compute_skill_trace requires at least 2 ordered tiers")
    if len({item[0] for item in normalized_tiers}) != len(normalized_tiers):
        raise ValueError("Duplicate tier_idx in skill_trace")

    decl_seeds, decl_err = _normalize_declared_seeds(expected_seeds)
    cohort_reasons: List[str] = []
    if extra_cohort_error:
        cohort_reasons.append(extra_cohort_error)
    tier_summaries: List[Dict[str, Any]] = []
    scores_by_tier_key: Dict[int, Dict[Tuple[int, str], float]] = {}
    all_tier_x: List[float] = []
    all_scores_y: List[float] = []
    key_scores: Dict[Tuple[int, str], List[Tuple[int, float]]] = defaultdict(list)
    seen_folders_across_tiers: set[str] = set()

    for tier_idx, tier_name, case_dirs, tier_seat in normalized_tiers:
        for c in case_dirs:
            if isinstance(c, (Path, str)):
                norm_f = os.path.normcase(os.path.abspath(str(c)))
                if norm_f in seen_folders_across_tiers:
                    cohort_reasons.append(f"duplicate campaign folder {c} across skill_trace tiers")
                seen_folders_across_tiers.add(norm_f)
        recs = [_extract_campaign_record(c, seat=tier_seat) for c in case_dirs]
        bad_id = next((r["_identity_mismatch"] for r in recs if r.get("_identity_mismatch")), None)
        if bad_id is not None and str(bad_id) not in cohort_reasons:
            cohort_reasons.append(str(bad_id))
        if any(r.get("_missing_rounds_tsv") for r in recs):
            cohort_reasons.append(f"missing rounds.tsv in skill_trace tier {tier_name}")
        scores = [r["score"] for r in recs]
        per_key: Dict[Tuple[int, str], float] = {}
        seen_tier_saves: set[str] = set()
        seen_tier_r1docs: set[str] = set()
        for r in recs:
            k = (r["seat"], r["seed"])
            if k in per_key:
                cohort_reasons.append(f"duplicate (seat, seed) {k} in skill_trace tier {tier_name}")
            sv_sha = r.get("_initial_save_sha256")
            if isinstance(sv_sha, str) and sv_sha:
                if sv_sha in seen_tier_saves:
                    cohort_reasons.append(f"duplicate initial.ew4save seed witness in skill_trace tier {tier_name}")
                seen_tier_saves.add(sv_sha)
            r1_sig = r.get("_r1doc_sig")
            if isinstance(r1_sig, str) and r1_sig:
                if r1_sig in seen_tier_r1docs:
                    cohort_reasons.append(f"duplicate Round-1 doctrine seed witness in skill_trace tier {tier_name}")
                seen_tier_r1docs.add(r1_sig)
            per_key[k] = r["score"]
            all_tier_x.append(float(tier_idx))
            all_scores_y.append(r["score"])
            key_scores[k].append((tier_idx, r["score"]))
        if not per_key:
            cohort_reasons.append(f"empty tier {tier_name} in skill_trace")
        scores_by_tier_key[tier_idx] = per_key
        tier_summaries.append({
            "tier_idx": tier_idx,
            "tier_name": tier_name,
            "n_runs": len(recs),
            "mean_score": statistics.mean(scores) if scores else 0.0,
            "median_score": statistics.median(scores) if scores else 0.0,
            "std_score": statistics.stdev(scores) if len(scores) >= 2 else 0.0,
            "mean_final_cities": statistics.mean(r["final_cities"] for r in recs) if recs else 0.0,
            "win_rate": sum(1 for r in recs if r["player_won"] is True) / max(1, len(recs)),
            "survival_rate": sum(1 for r in recs if r["survived"]) / max(1, len(recs)),
            "scores_by_seed": {f"{k[0]}:{k[1]}": v for k, v in sorted(per_key.items())},
        })

    tier_key_sets = [set(scores_by_tier_key[t["tier_idx"]].keys()) for t in tier_summaries]
    all_obs_seats = sorted({k[0] for ks in tier_key_sets for k in ks})
    if len(all_obs_seats) > 1:
        cohort_reasons.append(f"cross-seat skill_trace mixes seats {all_obs_seats}")
    if tier_key_sets and any(ks != tier_key_sets[0] for ks in tier_key_sets[1:]):
        cohort_reasons.append("mismatched campaign (seat, seed) sets across skill_trace tiers")
    if decl_err is not None:
        cohort_reasons.append(decl_err)
    elif decl_seeds is not None:
        for t_sum in tier_summaries:
            obs_t_seeds = {k.split(":", 1)[1] for k in t_sum["scores_by_seed"].keys() if ":" in k}
            if len(obs_t_seeds) != len(t_sum["scores_by_seed"]) or obs_t_seeds != set(decl_seeds):
                cohort_reasons.append("skill_trace tier seeds disagree with declared seeds")
                break

    if cohort_reasons:
        def _null_pair(idx_lo: int, name_lo: str, idx_hi: int, name_hi: str) -> Dict[str, Any]:
            common = sorted(set(scores_by_tier_key[idx_lo].keys()) & set(scores_by_tier_key[idx_hi].keys()))
            return {
                "lower_tier_idx": idx_lo,
                "lower_tier_name": name_lo,
                "higher_tier_idx": idx_hi,
                "higher_tier_name": name_hi,
                "matched_pairs": len(common),
                "wins": None,
                "losses": None,
                "ties": None,
                "win_rate": None,
                "strict_win_rate": None,
                "mean_delta": None,
                "median_delta": None,
                "sign_test_p_two_sided": None,
                "sign_test_p_one_sided": None,
                "wilcoxon_p_two_sided": None,
                "wilcoxon_p_one_sided": None,
            }

        out_st_inv: Dict[str, Any] = {
            "precision_mode": "float64_unrounded",
            "cohort_valid": False,
            "cohort_error": "; ".join(cohort_reasons),
            "n_tiers": len(tier_summaries),
            "tiers": tier_summaries,
            "ols_slope_beta": None,
            "tier_mean_ols_slope_beta": None,
            "spearman_rho_skill": None,
            "spearman_rho_raw": None,
            "spearman_rho_tier_means": None,
            "monotonic_tier_means": None,
            "adjacent_comparisons": [
                _null_pair(
                    tier_summaries[i]["tier_idx"],
                    tier_summaries[i]["tier_name"],
                    tier_summaries[i + 1]["tier_idx"],
                    tier_summaries[i + 1]["tier_name"],
                )
                for i in range(len(tier_summaries) - 1)
            ],
            "top_vs_bottom": _null_pair(
                tier_summaries[0]["tier_idx"],
                tier_summaries[0]["tier_name"],
                tier_summaries[-1]["tier_idx"],
                tier_summaries[-1]["tier_name"],
            ),
        }
        if decl_seeds is not None:
            out_st_inv["declared_seeds"] = decl_seeds
        return out_st_inv

    # Seed-centered scores isolate tier skill signal from seed difficulty variance
    centered_x: List[float] = []
    centered_y: List[float] = []
    for _, pairs in key_scores.items():
        if len(pairs) >= 2:
            m_k = sum(sc for _, sc in pairs) / len(pairs)
            for t_idx, sc in pairs:
                centered_x.append(float(t_idx))
                centered_y.append(sc - m_k)

    tier_xs = [float(t["tier_idx"]) for t in tier_summaries]
    tier_means = [float(t["mean_score"]) for t in tier_summaries]
    ols_beta = ols_slope(all_tier_x, all_scores_y)
    tier_mean_ols_beta = ols_slope(tier_xs, tier_means)
    rho_raw = spearman_rho(all_tier_x, all_scores_y)
    rho_matched = spearman_rho(centered_x, centered_y) if len(centered_x) >= 2 else rho_raw
    rho_tier_means = spearman_rho(tier_xs, tier_means)
    monotonic_tier_means = all(a < b for a, b in zip(tier_means, tier_means[1:]))

    def _compare_pair(idx_lo: int, name_lo: str, idx_hi: int, name_hi: str) -> Dict[str, Any]:
        map_lo = scores_by_tier_key[idx_lo]
        map_hi = scores_by_tier_key[idx_hi]
        common = sorted(set(map_lo.keys()) & set(map_hi.keys()))
        diffs = [map_hi[k] - map_lo[k] for k in common]
        wins = sum(1 for d in diffs if d > 1e-9)
        losses = sum(1 for d in diffs if d < -1e-9)
        ties = len(diffs) - wins - losses
        win_rate = (wins + 0.5 * ties) / len(diffs) if diffs else 0.0
        strict_wr = wins / len(diffs) if diffs else 0.0
        sign_p2, sign_p1 = exact_sign_test_p(wins, losses)
        wilc_p2, wilc_p1 = wilcoxon_signed_rank_p(diffs)
        return {
            "lower_tier_idx": idx_lo,
            "lower_tier_name": name_lo,
            "higher_tier_idx": idx_hi,
            "higher_tier_name": name_hi,
            "matched_pairs": len(common),
            "wins": wins,
            "losses": losses,
            "ties": ties,
            "win_rate": win_rate,
            "strict_win_rate": strict_wr,
            "mean_delta": statistics.mean(diffs) if diffs else 0.0,
            "median_delta": statistics.median(diffs) if diffs else 0.0,
            "sign_test_p_two_sided": sign_p2,
            "sign_test_p_one_sided": sign_p1,
            "wilcoxon_p_two_sided": wilc_p2,
            "wilcoxon_p_one_sided": wilc_p1,
        }

    adjacent_comparisons = [
        _compare_pair(
            tier_summaries[i]["tier_idx"],
            tier_summaries[i]["tier_name"],
            tier_summaries[i + 1]["tier_idx"],
            tier_summaries[i + 1]["tier_name"],
        )
        for i in range(len(tier_summaries) - 1)
    ]
    top_vs_bottom = _compare_pair(
        tier_summaries[0]["tier_idx"],
        tier_summaries[0]["tier_name"],
        tier_summaries[-1]["tier_idx"],
        tier_summaries[-1]["tier_name"],
    )

    return {
        "precision_mode": "float64_unrounded",
        "n_tiers": len(tier_summaries),
        "tiers": tier_summaries,
        "ols_slope_beta": ols_beta,
        "tier_mean_ols_slope_beta": tier_mean_ols_beta,
        "spearman_rho_skill": rho_matched,
        "spearman_rho_raw": rho_raw,
        "spearman_rho_tier_means": rho_tier_means,
        "monotonic_tier_means": monotonic_tier_means,
        "adjacent_comparisons": adjacent_comparisons,
        "top_vs_bottom": top_vs_bottom,
    }


def compute_replayability_metrics(
    seed_case_dirs: Sequence[Union[Path, str]],
    seat: Optional[int] = None,
    expected_seeds: Any = None,
) -> Dict[str, Any]:
    """Dim 7 — van Lent & Riedl Multi-Seed Replayability & Narrative Divergence."""
    dirs = [Path(d) for d in seed_case_dirs]
    if len(dirs) < 2:
        raise ValueError("compute_replayability_metrics requires at least 2 seed run directories")
    norm_dirs = [os.path.normcase(os.path.abspath(str(d))) for d in dirs]
    if len(norm_dirs) != len(set(norm_dirs)):
        raise ValueError("Duplicate seed run directory in replayability cohort")

    decl_seeds, decl_err = _normalize_declared_seeds(expected_seeds)
    fids = [_folder_campaign_identity(d) for d in dirs]
    exp_seeds = [fid.get("exp_seed") for fid in fids]
    exp_seats = [fid.get("exp_seat") for fid in fids]
    eff_hint_seeds: List[Optional[str]] = [
        str(fid["hint_seed"]).strip() if fid.get("hint_seed") is not None else None for fid in fids
    ]
    conflicting_idx: set[int] = {
        idx for idx, fid in enumerate(fids) if fid.get("sidecar_conflict")
    }
    first_by_save_sha: Dict[str, int] = {}
    first_by_r1doc: Dict[str, int] = {}
    for idx, fid in enumerate(fids):
        sv_sha = fid.get("initial_save_sha256")
        if isinstance(sv_sha, str) and sv_sha:
            if sv_sha in first_by_save_sha:
                p_idx = first_by_save_sha[sv_sha]
                if eff_hint_seeds[idx] != eff_hint_seeds[p_idx]:
                    conflicting_idx.add(idx)
                eff_hint_seeds[idx] = eff_hint_seeds[p_idx]
            else:
                first_by_save_sha[sv_sha] = idx
        r1_sig = fid.get("r1doc_sig")
        if isinstance(r1_sig, str) and r1_sig:
            if r1_sig in first_by_r1doc:
                p_idx = first_by_r1doc[r1_sig]
                if eff_hint_seeds[idx] != eff_hint_seeds[p_idx]:
                    conflicting_idx.add(idx)
                eff_hint_seeds[idx] = eff_hint_seeds[p_idx]
            else:
                first_by_r1doc[r1_sig] = idx
    obs_seeds = [s for s in eff_hint_seeds if s is not None]
    distinct_seeds = sorted(set(obs_seeds))
    obs_seats = [int(fid["hint_seat"]) for fid in fids if fid.get("hint_seat") is not None]
    distinct_seats = sorted(set(obs_seats))

    missing_exp_dirs = [
        str(d) for d, s, st in zip(dirs, exp_seeds, exp_seats) if s is None or st is None
    ]
    conflicting_exp_dirs = [str(dirs[idx]) for idx in sorted(conflicting_idx)]
    cohort_reasons: List[str] = []
    if conflicting_exp_dirs:
        cohort_reasons.append("conflicting campaign sidecar metadata across replayability cohort")
    if missing_exp_dirs:
        cohort_reasons.append("incomplete campaign seed metadata across replayability cohort")
    if len(distinct_seeds) < len(obs_seeds) or len(distinct_seeds) < len(dirs):
        cohort_reasons.append(
            f"replayability cohort has {len(distinct_seeds)} distinct seed(s) across {len(dirs)} runs"
        )
    if len(distinct_seats) > 1:
        cohort_reasons.append(f"cross-seat replayability cohort mixes seats {distinct_seats}")
    elif seat is not None and distinct_seats and int(seat) != distinct_seats[0]:
        cohort_reasons.append(f"requested seat {seat} disagrees with cohort experiment.tsv seat {distinct_seats[0]}")
    if decl_err is not None:
        cohort_reasons.append(decl_err)
    elif decl_seeds is not None:
        if len(obs_seeds) != len(dirs) or len(distinct_seeds) != len(decl_seeds) or set(distinct_seeds) != set(decl_seeds):
            cohort_reasons.append("replayability seeds disagree with declared seeds")

    if cohort_reasons:
        rep_seat_out: Optional[int] = (
            int(seat)
            if (seat is not None and distinct_seats == [int(seat)])
            else (distinct_seats[0] if len(distinct_seats) == 1 else None)
        )
        out_rep_inv: Dict[str, Any] = {
            "precision_mode": "float64_unrounded",
            "cohort_valid": False,
            "cohort_error": "; ".join(cohort_reasons),
            "case_dirs": [str(d) for d in dirs],
            "missing_experiment_dirs": missing_exp_dirs,
            "n_seeds": len(distinct_seeds),
            "n_runs": len(dirs),
            "n_seats": len(distinct_seats),
            "observed_seats": distinct_seats,
            "distinct_seeds": distinct_seeds,
            "seat": rep_seat_out,
            "focal_captured_city_jaccard_distance": None,
            "global_captured_city_jaccard_distance": None,
            "global_city_conqueror_jaccard_distance": None,
            "diplomatic_graph_jaccard_distance": None,
            "opening_axis_jsd": None,
            "focal_opening_sector_jsd": None,
            "focal_opening_target_jsd": None,
            "focal_city_milestone_levenshtein": None,
            "global_city_milestone_levenshtein": None,
            "entropy_retention_curve": {},
            "doctrine_entropy_retention_ratio": None,
        }
        if conflicting_exp_dirs:
            out_rep_inv["conflicting_experiment_dirs"] = conflicting_exp_dirs
        if decl_seeds is not None:
            out_rep_inv["declared_seeds"] = decl_seeds
        return out_rep_inv

    if seat is None:
        seat = distinct_seats[0] if distinct_seats else 0

    all_have_cities = all((d / "cities.tsv").is_file() for d in dirs)
    all_have_dip = all((d / "diplomacy-events.tsv").is_file() for d in dirs)
    all_have_rounds = all((d / "rounds.tsv").is_file() for d in dirs)
    all_have_tm = all((d / "theater-metrics.tsv").is_file() for d in dirs)

    focal_captured_sets: List[set[int]] = []
    global_captured_sets: List[set[int]] = []
    global_conqueror_sets: List[set[Tuple[int, int]]] = []
    dip_graph_sets: List[set[Tuple[int, int, str, str]]] = []
    opening_axis_global: List[Counter[Tuple[int, str]]] = []
    opening_sector_focal: List[Counter[str]] = []
    opening_target_focal: List[Counter[str]] = []
    focal_milestones: List[List[str]] = []
    global_milestones: List[List[str]] = []

    # Per-run checkpoint snapshots for R1..R36 entropy retention curve
    doc_by_round_seat: Dict[int, Dict[int, Counter[str]]] = defaultdict(lambda: defaultdict(Counter))
    sec_by_round_seat: Dict[int, Dict[int, Counter[str]]] = defaultdict(lambda: defaultdict(Counter))
    tgt_by_round_seat: Dict[int, Dict[int, Counter[str]]] = defaultdict(lambda: defaultdict(Counter))
    run_max_rounds: List[int] = []
    tm_max_rounds: List[int] = []

    for d in dirs:
        # 1. cities.tsv (require complete cohort)
        if all_have_cities:
            c_rows = list(records(d / "cities.tsv"))
            c_rows.sort(key=lambda r: (_safe_int(r.get("round"), 0), _safe_int(r.get("step"), 0)))
            focal_caps: set[int] = set()
            global_caps: set[int] = set()
            global_conq: set[Tuple[int, int]] = set()
            f_seq: List[str] = []
            g_seq: List[str] = []
            for r in c_rows:
                tile = int(r["tile"])
                prev_s = int(r["previous_seat"])
                new_s = int(r["new_seat"])
                global_caps.add(tile)
                global_conq.add((tile, new_s))
                g_tok = f"{tile}:{new_s}"
                if not g_seq or g_seq[-1] != g_tok:
                    g_seq.append(g_tok)
                if new_s == seat:
                    focal_caps.add(tile)
                if new_s == seat or prev_s == seat:
                    f_tok = f"{tile}:{new_s}"
                    if not f_seq or f_seq[-1] != f_tok:
                        f_seq.append(f_tok)
            focal_captured_sets.append(focal_caps)
            global_captured_sets.append(global_caps)
            global_conqueror_sets.append(global_conq)
            focal_milestones.append(f_seq)
            global_milestones.append(g_seq)

        # 2. diplomacy-events.tsv (require complete cohort)
        if all_have_dip:
            edges: set[Tuple[int, int, str, str]] = set()
            for r in records(d / "diplomacy-events.tsv"):
                a = _safe_int(r.get("actor_a", r.get("country_a", -1)), -1)
                b = _safe_int(r.get("actor_b", r.get("country_b", -1)), -1)
                new_st = str(r.get("new_status", "")).strip().lower()
                reason = str(r.get("reason", "")).strip().lower()
                edges.add((a, b, new_st, reason))
            dip_graph_sets.append(edges)

        # 3. rounds.tsv (require complete cohort for opening axes + focus/target entropies)
        if all_have_rounds:
            oa_glob: Counter[Tuple[int, str]] = Counter()
            os_foc: Counter[str] = Counter()
            ot_foc: Counter[str] = Counter()
            max_r = 1
            for r in records(d / "rounds.tsv"):
                rnd = int(r["round"])
                c_seat = int(r["seat"])
                if rnd > max_r:
                    max_r = rnd
                sec = str(r.get("sector", "-1")).strip()
                tgt = str(r.get("target", "-1")).strip()
                if 1 <= rnd <= 5:
                    if sec != "-1":
                        oa_glob[(c_seat, sec)] += 1
                    if c_seat == seat:
                        if sec != "-1":
                            os_foc[sec] += 1
                        if tgt != "-1":
                            ot_foc[tgt] += 1
                if rnd in (1, 2, 6, 12, 24, 36):
                    sec_by_round_seat[rnd][c_seat][sec] += 1
                    tgt_by_round_seat[rnd][c_seat][tgt] += 1
            run_max_rounds.append(max_r)
            opening_axis_global.append(oa_glob)
            opening_sector_focal.append(os_foc)
            opening_target_focal.append(ot_foc)

        # 4. theater-metrics.tsv (require complete cohort so a subset never masquerades as full cohort)
        if all_have_tm:
            max_tm_r = 0
            for r in records(d / "theater-metrics.tsv"):
                rnd = int(r["round"])
                if rnd > max_tm_r:
                    max_tm_r = rnd
                if rnd in (1, 2, 6, 12, 24, 36):
                    doc_by_round_seat[rnd][int(r["seat"])][r["doctrine"]] += 1
            tm_max_rounds.append(max_tm_r)

    def _mean_pairwise(items: Sequence[Any], dist_fn) -> float:
        vals = [
            dist_fn(items[i], items[j])
            for i in range(len(items))
            for j in range(i + 1, len(items))
        ]
        return (sum(vals) / len(vals)) if vals else 0.0

    focal_city_j: Optional[float] = _mean_pairwise(focal_captured_sets, jaccard_distance) if all_have_cities else None
    global_city_j: Optional[float] = _mean_pairwise(global_captured_sets, jaccard_distance) if all_have_cities else None
    global_conq_j: Optional[float] = _mean_pairwise(global_conqueror_sets, jaccard_distance) if all_have_cities else None
    dip_j: Optional[float] = _mean_pairwise(dip_graph_sets, jaccard_distance) if all_have_dip else None

    opening_jsd_global: Optional[float] = _mean_pairwise(opening_axis_global, jensen_shannon_divergence) if all_have_rounds else None
    opening_jsd_focal_sec: Optional[float] = _mean_pairwise(opening_sector_focal, jensen_shannon_divergence) if all_have_rounds else None
    opening_jsd_focal_tgt: Optional[float] = _mean_pairwise(opening_target_focal, jensen_shannon_divergence) if all_have_rounds else None

    focal_lev: Optional[float] = _mean_pairwise(focal_milestones, normalized_levenshtein_distance) if all_have_cities else None
    global_lev: Optional[float] = _mean_pairwise(global_milestones, normalized_levenshtein_distance) if all_have_cities else None

    # Entropy retention curve across R1..R36 (every checkpoint reached by >= 2 runs)
    reach_rounds_src = run_max_rounds if all_have_rounds else (tm_max_rounds if all_have_tm else [])
    checkpoints = [
        ep for ep in (1, 2, 6, 12, 24, 36)
        if sum(1 for mr in reach_rounds_src if mr >= ep) >= 2
    ]
    entropy_curve: Dict[str, Dict[str, Any]] = {}
    for ep in checkpoints:
        doc_h = [shannon_entropy_bits(c) for c in doc_by_round_seat[ep].values() if sum(c.values()) > 0] if all_have_tm else []
        sec_h = [shannon_entropy_bits(c) for c in sec_by_round_seat[ep].values() if sum(c.values()) > 0] if all_have_rounds else []
        tgt_h = [shannon_entropy_bits(c) for c in tgt_by_round_seat[ep].values() if sum(c.values()) > 0] if all_have_rounds else []
        entropy_curve[f"R{ep}"] = {
            "seeds_reaching_round": sum(1 for mr in reach_rounds_src if mr >= ep),
            "mean_doctrine_entropy_bits": (statistics.mean(doc_h) if doc_h else None) if all_have_tm else None,
            "diverse_doctrine_nations": (sum(1 for h in doc_h if h > 0.0) if doc_h else 0) if all_have_tm else None,
            "mean_focus_sector_entropy_bits": (statistics.mean(sec_h) if sec_h else 0.0) if all_have_rounds else None,
            "diverse_focus_sector_nations": sum(1 for h in sec_h if h > 0.0) if all_have_rounds else None,
            "mean_target_entropy_bits": (statistics.mean(tgt_h) if tgt_h else 0.0) if all_have_rounds else None,
            "diverse_target_nations": sum(1 for h in tgt_h if h > 0.0) if all_have_rounds else None,
        }

    retention_ratio: Optional[float] = None
    if all_have_tm and checkpoints:
        h_first = entropy_curve[f"R{checkpoints[0]}"]["mean_doctrine_entropy_bits"]
        h_last = entropy_curve[f"R{checkpoints[-1]}"]["mean_doctrine_entropy_bits"]
        if h_first is not None and h_last is not None and h_first > 1e-9:
            retention_ratio = h_last / h_first

    return {
        "precision_mode": "float64_unrounded",
        "case_dirs": [str(d) for d in dirs],
        "n_seeds": len(dirs),
        "seat": seat,
        "focal_captured_city_jaccard_distance": focal_city_j,
        "global_captured_city_jaccard_distance": global_city_j,
        "global_city_conqueror_jaccard_distance": global_conq_j,
        "diplomatic_graph_jaccard_distance": dip_j,
        "opening_axis_jsd": opening_jsd_global,
        "focal_opening_sector_jsd": opening_jsd_focal_sec,
        "focal_opening_target_jsd": opening_jsd_focal_tgt,
        "focal_city_milestone_levenshtein": focal_lev,
        "global_city_milestone_levenshtein": global_lev,
        "entropy_retention_curve": entropy_curve,
        "doctrine_entropy_retention_ratio": retention_ratio,
    }


def _first_present(row: Dict[str, Any], keys: Sequence[str], default: Optional[float] = None) -> Optional[float]:
    for k in keys:
        if k in row and row[k] not in (None, ""):
            return _safe_float(row[k], 0.0 if default is None else default)
    return default


def _first_present_str(row: Dict[str, Any], keys: Sequence[str]) -> Optional[str]:
    for k in keys:
        if k in row and row[k] not in (None, ""):
            return str(row[k])
    return None


def _norm_pairwise_diff(a: float, b: float, scale_floor: float = 1.0) -> float:
    denom = max(scale_floor, abs(a), abs(b))
    return min(1.0, abs(a - b) / denom)


def _pareto_dominates(u_a: Sequence[float], u_b: Sequence[float], eps: float = 1e-9) -> bool:
    return (
        all(a >= b - eps for a, b in zip(u_a, u_b))
        and any(a > b + eps for a, b in zip(u_a, u_b))
    )


def compute_agency_metrics(
    counterfactual_tsv: Union[Path, str, Sequence[Dict[str, Any]]],
) -> Dict[str, Any]:
    """Dim 5 — Sid Meier Interesting Decisions: Causal Downstream Divergence & 4-Axis Pareto Non-Dominance."""
    source_tsv: Optional[str] = None
    if isinstance(counterfactual_tsv, (Path, str)):
        source_tsv = str(counterfactual_tsv)
        rows = list(records(Path(counterfactual_tsv)))
    else:
        rows = list(counterfactual_tsv)
    if not rows:
        raise ValueError("Empty counterfactual agency dataset")

    # Group by decision checkpoint if multiple checkpoints exist in the TSV
    groups: Dict[str, List[Dict[str, Any]]] = defaultdict(list)
    for row in rows:
        gid = _first_present_str(row, ("decision_id", "checkpoint", "case_id"))
        if gid is None:
            if any(k in row for k in ("seed", "seat", "round")):
                gid = f"{row.get('scenario', '')}:{row.get('seed', '')}:{row.get('seat', '')}:{row.get('round', '')}"
            else:
                gid = "default"
        groups[gid].append(row)

    decision_reports: List[Dict[str, Any]] = []
    for gid, g_rows in sorted(groups.items()):
        if len(g_rows) < 2:
            continue
        options = []
        for idx, r in enumerate(g_rows):
            opt_name = _first_present_str(
                r, ("option", "branch", "choice", "action", "doctrine", "label", "candidate_id")
            ) or f"opt_{idx}"

            city_set_str = _first_present_str(r, ("owned_cities", "captured_cities", "city_tiles", "city_set"))
            city_set = _parse_id_set(city_set_str) if city_set_str is not None else None
            city_val = _first_present(r, ("final_cities", "cities", "net_cities", "cities_delta", "axis_territory"), 0.0) or 0.0

            front_set_str = _first_present_str(r, ("front_tiles", "unit_tiles", "active_sectors", "target_tiles", "sectors"))
            front_set = _parse_id_set(front_set_str) if front_set_str is not None else None
            front_val = _first_present(r, ("front_shift", "front_progress", "front_score", "sector", "isolated_units"), 0.0) or 0.0

            str_val = _first_present(r, ("final_strength", "strength", "own_strength", "force_strength", "strength_delta", "axis_force"), 0.0) or 0.0

            econ_explicit = _first_present(r, ("econ_score", "economy_score", "economy", "treasury", "econ_delta", "axis_economy"))
            if econ_explicit is not None:
                econ_val = econ_explicit
            else:
                g_val = _first_present(r, ("final_gold", "gold", "money"), 0.0) or 0.0
                i_val = _first_present(r, ("final_industry", "industry"), 0.0) or 0.0
                f_val = _first_present(r, ("final_food", "food"), 0.0) or 0.0
                econ_val = g_val + i_val + 0.5 * f_val

            # 4-axis utility vector (all higher-is-better)
            u_territory = _first_present(r, ("axis_territory", "territory_score", "net_cities", "cities_delta", "final_cities", "cities"), city_val) or 0.0
            u_force = _first_present(r, ("axis_force", "force_score", "force_preservation", "strength_delta", "final_strength", "strength"), str_val) or 0.0
            u_economy = _first_present(r, ("axis_economy", "economy_score", "econ_delta", "econ_score"), econ_val) or 0.0
            u_coalition = _first_present(
                r,
                (
                    "axis_coalition", "axis_strategic", "axis_tempo", "coalition_score",
                    "ally_cities_delta", "ally_cities", "hegemony_controlled",
                    "objective_score", "enemy_losses", "kills", "front_security",
                ),
            )
            if u_coalition is None:
                iso = _first_present(r, ("isolated_units",), 0.0) or 0.0
                u_coalition = -iso

            options.append({
                "name": opt_name,
                "city_set": city_set,
                "city_val": city_val,
                "front_set": front_set,
                "front_val": front_val,
                "str_val": str_val,
                "econ_val": econ_val,
                "axes": (u_territory, u_force, u_economy, u_coalition),
            })

        cdd_city_pairs: List[float] = []
        cdd_front_pairs: List[float] = []
        cdd_str_pairs: List[float] = []
        cdd_econ_pairs: List[float] = []
        n_opt = len(options)

        for i in range(n_opt):
            for j in range(i + 1, n_opt):
                oi, oj = options[i], options[j]
                if oi["city_set"] is not None and oj["city_set"] is not None:
                    cdd_city_pairs.append(jaccard_distance(oi["city_set"], oj["city_set"]))
                else:
                    cdd_city_pairs.append(_norm_pairwise_diff(oi["city_val"], oj["city_val"], 1.0))

                if oi["front_set"] is not None and oj["front_set"] is not None:
                    cdd_front_pairs.append(jaccard_distance(oi["front_set"], oj["front_set"]))
                else:
                    cdd_front_pairs.append(_norm_pairwise_diff(oi["front_val"], oj["front_val"], 1.0))

                cdd_str_pairs.append(_norm_pairwise_diff(oi["str_val"], oj["str_val"], 10.0))
                cdd_econ_pairs.append(_norm_pairwise_diff(oi["econ_val"], oj["econ_val"], 10.0))

        cdd_city = sum(cdd_city_pairs) / len(cdd_city_pairs)
        cdd_front = sum(cdd_front_pairs) / len(cdd_front_pairs)
        cdd_str = sum(cdd_str_pairs) / len(cdd_str_pairs)
        cdd_econ = sum(cdd_econ_pairs) / len(cdd_econ_pairs)
        cdd_comp = 0.25 * (cdd_city + cdd_front + cdd_str + cdd_econ)

        # 4-Axis Pareto frontier & Opportunity Cost
        non_dominated: List[str] = []
        dominated_by: Dict[str, List[str]] = {}
        for i in range(n_opt):
            doms = [
                options[j]["name"]
                for j in range(n_opt)
                if i != j and _pareto_dominates(options[j]["axes"], options[i]["axes"])
            ]
            if not doms:
                non_dominated.append(options[i]["name"])
            else:
                dominated_by[options[i]["name"]] = doms

        pareto_ratio = len(non_dominated) / n_opt
        has_no_brainer = (len(non_dominated) == 1 and n_opt >= 2)

        # Opportunity cost: for each non-dominated option, max normalized sacrifice on any axis vs best option
        axis_max = [max(o["axes"][k] for o in options) for k in range(4)]
        axis_min = [min(o["axes"][k] for o in options) for k in range(4)]
        nd_set = set(non_dominated)
        opp_costs: List[float] = []
        for o in options:
            if o["name"] not in nd_set:
                continue
            sacrifices = []
            for k in range(4):
                span = axis_max[k] - axis_min[k]
                if span > 1e-9:
                    sacrifices.append((axis_max[k] - o["axes"][k]) / span)
            opp_costs.append(max(sacrifices) if sacrifices else 0.0)
        mean_opp_cost = sum(opp_costs) / len(opp_costs) if opp_costs else 0.0

        decision_reports.append({
            "decision_id": gid,
            "n_options": n_opt,
            "cdd_city": cdd_city,
            "cdd_front": cdd_front,
            "cdd_str": cdd_str,
            "cdd_econ": cdd_econ,
            "cdd_composite": cdd_comp,
            "pareto_non_dominated_count": len(non_dominated),
            "pareto_non_dominated_options": non_dominated,
            "dominated_options": dominated_by,
            "pareto_non_dominance_ratio": pareto_ratio,
            "has_no_brainer": has_no_brainer,
            "mean_opportunity_cost": mean_opp_cost,
        })

    if not decision_reports:
        raise ValueError("No counterfactual decision group had >= 2 options")

    n_dec = len(decision_reports)
    out_ag: Dict[str, Any] = {
        "precision_mode": "float64_unrounded",
        "decisions_evaluated": n_dec,
        "cdd_city": sum(d["cdd_city"] for d in decision_reports) / n_dec,
        "cdd_front": sum(d["cdd_front"] for d in decision_reports) / n_dec,
        "cdd_str": sum(d["cdd_str"] for d in decision_reports) / n_dec,
        "cdd_econ": sum(d["cdd_econ"] for d in decision_reports) / n_dec,
        "cdd_composite": sum(d["cdd_composite"] for d in decision_reports) / n_dec,
        "pareto_non_dominance_ratio": sum(d["pareto_non_dominance_ratio"] for d in decision_reports) / n_dec,
        "no_brainer_rate": sum(1 for d in decision_reports if d["has_no_brainer"]) / n_dec,
        "mean_opportunity_cost": sum(d["mean_opportunity_cost"] for d in decision_reports) / n_dec,
        "decisions": decision_reports,
    }
    if source_tsv is not None:
        out_ag["source_tsv"] = source_tsv
    return out_ag


def compute_blunder_recovery_metrics(
    clean_dir: Union[Path, str, Dict[str, Any]],
    blunder_local_dir: Union[Path, str, Dict[str, Any]],
    blunder_enhanced_dir: Union[Path, str, Dict[str, Any]],
    seat: Optional[int] = None,
    expected_seed: Optional[Union[str, int]] = None,
) -> Dict[str, Any]:
    """Dim 6 — Gomme & Bartle Mistake Recovery Elasticity R_rec."""
    clean = _extract_campaign_record(clean_dir, seat=seat)
    eff_seat = seat if seat is not None else clean["seat"]
    loc_seat_arg = eff_seat if (isinstance(blunder_local_dir, dict) and "seat" not in blunder_local_dir) else seat
    enh_seat_arg = eff_seat if (isinstance(blunder_enhanced_dir, dict) and "seat" not in blunder_enhanced_dir) else seat
    b_loc = _extract_campaign_record(blunder_local_dir, seat=loc_seat_arg)
    b_enh = _extract_campaign_record(blunder_enhanced_dir, seat=enh_seat_arg)

    c_seed = str(clean["seed"]).strip()
    l_seed = str(b_loc["seed"]).strip()
    e_seed = str(b_enh["seed"]).strip()
    seeds_match = (c_seed == l_seed == e_seed) and (
        expected_seed is None or c_seed == str(expected_seed).strip()
    )
    seats_match = (clean["seat"] == b_loc["seat"] == b_enh["seat"]) and all(
        rec.get("_exp_seat") in (None, clean["seat"]) for rec in (clean, b_loc, b_enh)
    )
    no_rec_mismatch = all(not rec.get("_identity_mismatch") for rec in (clean, b_loc, b_enh))
    loc_init_sha = b_loc.get("_initial_save_sha256")
    enh_init_sha = b_enh.get("_initial_save_sha256")
    if loc_init_sha is not None or enh_init_sha is not None:
        checkpoint_ok = (loc_init_sha is not None and loc_init_sha == enh_init_sha)
    else:
        checkpoint_ok = True
    triplet_valid = bool(seeds_match and seats_match and no_rec_mismatch and checkpoint_ok)

    u_clean = clean["score"]
    u_loc = b_loc["score"]
    u_enh = b_enh["score"]

    damage_local = u_clean - u_loc
    damage_enhanced = u_clean - u_enh
    recovery_gain = u_enh - u_loc
    blunder_effective = damage_local > 1e-6

    missing_rounds_any = any(rec.get("_missing_rounds_tsv") for rec in (clean, b_loc, b_enh))
    transient_witness: Optional[Dict[str, Any]] = None
    if not triplet_valid:
        r_rec: Optional[float] = None
        transient_alignment = "mismatched_campaign_identity"
    elif missing_rounds_any:
        r_rec = None
        transient_alignment = "missing_round_identity"
    elif blunder_effective:
        r_rec = recovery_gain / damage_local
        transient_alignment = "common_round"
    else:
        # Pair transient blunder troughs strictly by common campaign round (never raw array index).
        if clean.get("has_round_identity") and b_loc.get("has_round_identity"):
            c_pbr = clean.get("power_by_round") or {}
            l_pbr = b_loc.get("power_by_round") or {}
            shared_rounds = sorted(set(c_pbr.keys()) & set(l_pbr.keys()))
            best_round = max(shared_rounds, key=lambda r: (c_pbr[r] - l_pbr[r], -r)) if shared_rounds else None
            max_gap = (c_pbr[best_round] - l_pbr[best_round]) if best_round is not None else 0.0
            r_rec = (recovery_gain / max_gap) if max_gap > 1e-6 else None
            transient_alignment = "common_round"
            transient_witness = {
                "clean_power_by_round": {str(r): c_pbr[r] for r in sorted(c_pbr.keys())},
                "blunder_local_power_by_round": {str(r): l_pbr[r] for r in sorted(l_pbr.keys())},
                "shared_rounds": shared_rounds,
                "max_gap_round": best_round if max_gap > 1e-6 else None,
                "transient_gap": max_gap if max_gap > 1e-6 else None,
            }
        elif not (clean.get("power_curve") and b_loc.get("power_curve")):
            r_rec = None
            transient_alignment = "common_round"
            transient_witness = {
                "clean_power_by_round": {},
                "blunder_local_power_by_round": {},
                "shared_rounds": [],
                "max_gap_round": None,
                "transient_gap": None,
            }
        else:
            r_rec = None
            transient_alignment = "missing_round_identity"

    # Trough-to-final rebound inside enhanced run
    e_curve = b_enh.get("power_curve") or []
    trough_recovery = 0.0
    if len(e_curve) >= 2:
        trough = min(e_curve)
        peak_ref = max(max(e_curve), 1.0)
        trough_recovery = (e_curve[-1] - trough) / peak_ref

    out_br: Dict[str, Any] = {
        "precision_mode": "float64_unrounded",
        "transient_alignment": transient_alignment,
        "seat": eff_seat,
        "seed": clean["seed"],
        "clean_score": u_clean,
        "blunder_local_score": u_loc,
        "blunder_enhanced_score": u_enh,
        "clean_final_cities": clean["final_cities"],
        "blunder_local_final_cities": b_loc["final_cities"],
        "blunder_enhanced_final_cities": b_enh["final_cities"],
        "clean_survived": clean["survived"],
        "local_survived": b_loc["survived"],
        "enhanced_survived": b_enh["survived"],
        "blunder_damage_local": damage_local,
        "blunder_damage_enhanced": damage_enhanced,
        "recovery_gain_enhanced_vs_local": recovery_gain,
        "blunder_effective": blunder_effective,
        "recovery_elasticity": r_rec,
        "trough_recovery_enhanced": trough_recovery,
    }
    if not triplet_valid:
        out_br["triplet_valid"] = False
        out_br["clean_seed"] = c_seed
        out_br["blunder_local_seed"] = l_seed
        out_br["blunder_enhanced_seed"] = e_seed
        out_br["checkpoint_matched"] = checkpoint_ok
    if transient_witness is not None:
        out_br.update(transient_witness)
    if "folder" in clean and "folder" in b_loc and "folder" in b_enh:
        out_br["clean_folder"] = clean["folder"]
        out_br["blunder_local_folder"] = b_loc["folder"]
        out_br["blunder_enhanced_folder"] = b_enh["folder"]
    return out_br


# ---------------------------------------------------------------------------
# Batch Metrics Dispatcher & Synthetic + Real-Log Self-Test Suite
# ---------------------------------------------------------------------------

def run_batch_metrics(spec: Dict[str, Any], cli_seat: Optional[int] = None) -> Dict[str, Any]:
    """Run any combination of batch metric aggregators specified by JSON config."""
    out: Dict[str, Any] = {}
    has_outer_seat = "seat" in spec and spec["seat"] is not None
    outer_decl_seat: Optional[int] = int(spec["seat"]) if has_outer_seat else None
    active_streams = sum(
        bool(spec.get(k))
        for k in ("skill_trace", "tiers", "replayability", "blunder_recovery", "triplets")
    )
    outer_seeds = spec.get("seeds") if ("seeds" in spec and active_streams == 1) else None

    st_spec_key = "skill_trace" if ("skill_trace" in spec and spec["skill_trace"]) else (
        "tiers" if ("tiers" in spec and spec["tiers"]) else None
    )
    if st_spec_key is not None:
        st_cfg = spec[st_spec_key]
        if isinstance(st_cfg, dict) and "seat" in st_cfg and st_cfg["seat"] is not None:
            st_default_decl_seat: Optional[int] = int(st_cfg["seat"])
            st_env_conflict = has_outer_seat and outer_decl_seat != st_default_decl_seat
        else:
            st_default_decl_seat = outer_decl_seat
            st_env_conflict = False
        st_seeds = st_cfg["seeds"] if (isinstance(st_cfg, dict) and "seeds" in st_cfg) else outer_seeds
        tiers_raw = st_cfg["tiers"] if isinstance(st_cfg, dict) else st_cfg
        st_cli_conflict: Optional[str] = "outer seat conflicts with inner skill_trace seat" if st_env_conflict else None
        tiers_eff: Any = tiers_raw
        if isinstance(tiers_raw, list):
            tiers_eff = []
            for t in tiers_raw:
                if isinstance(t, dict):
                    t_decl = int(t["seat"]) if ("seat" in t and t["seat"] is not None) else st_default_decl_seat
                    if cli_seat is not None and t_decl is not None and t_decl != int(cli_seat) and st_cli_conflict is None:
                        st_cli_conflict = f"CLI --seat {cli_seat} conflicts with batch skill_trace seat"
                    t_eff_seat = int(cli_seat) if cli_seat is not None else t_decl
                    tiers_eff.append({**t, "seat": t_eff_seat} if t_eff_seat is not None else t)
                else:
                    if cli_seat is not None and st_default_decl_seat is not None and st_default_decl_seat != int(cli_seat) and st_cli_conflict is None:
                        st_cli_conflict = f"CLI --seat {cli_seat} conflicts with batch skill_trace seat"
                    tiers_eff.append(t)
        st_seat = int(cli_seat) if cli_seat is not None else st_default_decl_seat
        st_res = compute_skill_trace(
            tiers_eff,
            seat=st_seat,
            expected_seeds=st_seeds,
            extra_cohort_error=st_cli_conflict,
        )
        out["skill_trace"] = st_res

    if "replayability" in spec and spec["replayability"]:
        rep_cfg = spec["replayability"]
        if isinstance(rep_cfg, dict) and "seat" in rep_cfg and rep_cfg["seat"] is not None:
            rep_decl_seat: Optional[int] = int(rep_cfg["seat"])
            rep_env_conflict = has_outer_seat and outer_decl_seat != rep_decl_seat
        else:
            rep_decl_seat = outer_decl_seat
            rep_env_conflict = False
        rep_seat = int(cli_seat) if cli_seat is not None else rep_decl_seat
        rep_seeds = rep_cfg["seeds"] if (isinstance(rep_cfg, dict) and "seeds" in rep_cfg) else outer_seeds
        rep_dirs = rep_cfg["case_dirs"] if isinstance(rep_cfg, dict) else rep_cfg
        rep_res = compute_replayability_metrics(rep_dirs, seat=rep_seat, expected_seeds=rep_seeds)
        if rep_env_conflict or (
            cli_seat is not None and rep_decl_seat is not None and rep_decl_seat != int(cli_seat)
        ):
            rep_res["cohort_valid"] = False
            rep_res["cohort_error"] = (
                "outer seat conflicts with inner replayability seat"
                if rep_env_conflict
                else f"CLI --seat {cli_seat} conflicts with batch replayability seat"
            )
            rep_res["seat"] = None
            for rk in (
                "focal_captured_city_jaccard_distance",
                "global_captured_city_jaccard_distance",
                "global_city_conqueror_jaccard_distance",
                "diplomatic_graph_jaccard_distance",
                "opening_axis_jsd",
                "focal_opening_sector_jsd",
                "focal_opening_target_jsd",
                "focal_city_milestone_levenshtein",
                "global_city_milestone_levenshtein",
                "doctrine_entropy_retention_ratio",
            ):
                rep_res[rk] = None
            rep_res["entropy_retention_curve"] = {}
        out["replayability"] = rep_res

    if "agency" in spec and spec["agency"]:
        ag_cfg = spec["agency"]
        ag_path = ag_cfg["tsv"] if isinstance(ag_cfg, dict) else ag_cfg
        out["agency"] = compute_agency_metrics(ag_path)

    br_spec_key = "blunder_recovery" if ("blunder_recovery" in spec and spec["blunder_recovery"]) else (
        "triplets" if ("triplets" in spec and spec["triplets"]) else None
    )
    if br_spec_key is not None:
        br_cfg = spec[br_spec_key]
        if isinstance(br_cfg, dict) and "triplets" in br_cfg:
            if "seat" in br_cfg and br_cfg["seat"] is not None:
                br_default_decl_seat: Optional[int] = int(br_cfg["seat"])
                br_env_conflict = has_outer_seat and outer_decl_seat != br_default_decl_seat
            else:
                br_default_decl_seat = outer_decl_seat
                br_env_conflict = False
            br_seeds_raw = br_cfg["seeds"] if "seeds" in br_cfg else outer_seeds
            triplets = br_cfg["triplets"]
        else:
            br_default_decl_seat = outer_decl_seat
            br_env_conflict = False
            br_seeds_raw = outer_seeds
            triplets = br_cfg if isinstance(br_cfg, list) else [br_cfg]
        decl_br_seeds, decl_br_err = _normalize_declared_seeds(br_seeds_raw)
        br_results: List[Dict[str, Any]] = []
        for t in triplets:
            t_decl_seat = (
                int(t["seat"])
                if (isinstance(t, dict) and "seat" in t and t["seat"] is not None)
                else br_default_decl_seat
            )
            eff_t_seat = int(cli_seat) if cli_seat is not None else t_decl_seat
            r = compute_blunder_recovery_metrics(
                t["clean_dir"],
                t["blunder_local_dir"],
                t["blunder_enhanced_dir"],
                seat=eff_t_seat,
                expected_seed=t.get("seed") if isinstance(t, dict) else None,
            )
            if br_env_conflict or (
                cli_seat is not None and t_decl_seat is not None and t_decl_seat != int(cli_seat)
            ):
                r["triplet_valid"] = False
                r["recovery_elasticity"] = None
                r["transient_alignment"] = "mismatched_campaign_identity"
            br_results.append(r)
        seen_br_campaigns: set[Tuple[int, str]] = set()
        seen_br_folders: set[str] = set()
        has_duplicate_campaign = False
        for r in br_results:
            ck = (int(r["seat"]), str(r["seed"]).strip())
            if ck in seen_br_campaigns:
                has_duplicate_campaign = True
            seen_br_campaigns.add(ck)
            for fk in ("clean_folder", "blunder_local_folder", "blunder_enhanced_folder"):
                if isinstance(r.get(fk), str) and r[fk].strip():
                    nf = os.path.normcase(os.path.abspath(r[fk]))
                    if nf in seen_br_folders:
                        has_duplicate_campaign = True
                    seen_br_folders.add(nf)
        has_invalid_triplet = any(r.get("triplet_valid") is False for r in br_results)
        has_seed_decl_mismatch = (
            decl_br_err is not None
            or (
                decl_br_seeds is not None
                and (
                    len(br_results) != len(decl_br_seeds)
                    or {str(r["seed"]).strip() for r in br_results} != set(decl_br_seeds)
                )
            )
        )
        has_missing_id = any(r.get("transient_alignment") == "missing_round_identity" for r in br_results)
        valid_r = [r["recovery_elasticity"] for r in br_results if r["recovery_elasticity"] is not None]
        if has_invalid_triplet or has_duplicate_campaign or has_seed_decl_mismatch:
            align_reason = (
                "mismatched_campaign_identity"
                if has_invalid_triplet
                else ("duplicate_campaign_identity" if has_duplicate_campaign else "mismatched_declared_seeds")
            )
            br_inv_out: Dict[str, Any] = {
                "precision_mode": "float64_unrounded",
                "transient_alignment": align_reason,
                "triplet_valid": False,
                "n_cases": len(br_results),
                "mean_recovery_elasticity": None,
                "enhanced_survival_rate": sum(1 for r in br_results if r["enhanced_survived"]) / max(1, len(br_results)),
                "cases": br_results,
            }
            if decl_br_seeds is not None:
                br_inv_out["declared_seeds"] = decl_br_seeds
            out["blunder_recovery"] = br_inv_out
        else:
            out["blunder_recovery"] = {
                "precision_mode": "float64_unrounded",
                "transient_alignment": "missing_round_identity" if has_missing_id else "common_round",
                "n_cases": len(br_results),
                "mean_recovery_elasticity": None if has_missing_id else (statistics.mean(valid_r) if valid_r else None),
                "enhanced_survival_rate": sum(1 for r in br_results if r["enhanced_survived"]) / max(1, len(br_results)),
                "cases": br_results,
            }

    if "experience_runs" in spec and spec["experience_runs"]:
        exp_items: List[Dict[str, Any]] = []
        seen_exp_runs: set[Tuple[str, int]] = set()
        seen_exp_dirs_by_seat: Dict[int, List[Path]] = defaultdict(list)
        for item in spec["experience_runs"]:
            d_p = item["dir"] if isinstance(item, dict) else item
            item_decl_seat = (
                int(item["seat"])
                if (isinstance(item, dict) and "seat" in item and item["seat"] is not None)
                else outer_decl_seat
            )
            if cli_seat is not None and item_decl_seat is not None and item_decl_seat != int(cli_seat):
                raise ValueError(
                    f"CLI --seat {cli_seat} conflicts with declared experience_runs seat {item_decl_seat}"
                )
            s_p = int(cli_seat) if cli_seat is not None else item_decl_seat
            res_m = experience_metrics(d_p, seat=s_p)
            seat_m = int(res_m["seat"])
            cur_dir = Path(d_p)
            rk = (os.path.normcase(os.path.abspath(str(d_p))), seat_m)
            if rk in seen_exp_runs or any(_same_campaign_observation(prev_d, cur_dir) for prev_d in seen_exp_dirs_by_seat[seat_m]):
                raise ValueError(f"Duplicate campaign observation {rk} in experience_runs")
            seen_exp_runs.add(rk)
            seen_exp_dirs_by_seat[seat_m].append(cur_dir)
            exp_items.append(res_m)
        out["experience_runs"] = exp_items

    return out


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
    for fn in ("commands.tsv", "final.ew4save", "rounds.tsv", "theater-metrics.tsv", "cities.tsv", "merit-ledger.tsv", "unit-lineage.tsv"):
        p1 = d1 / fn
        p2 = d2 / fn
        if p1.is_file() and p2.is_file():
            if fn.endswith(".tsv"):
                return _same_tsv_records(p1, p2)
            return hashlib.sha256(p1.read_bytes()).hexdigest() == hashlib.sha256(p2.read_bytes()).hexdigest()
    if r1_exp and r2_exp:
        cfg_keys = ("scenario", "seat", "seed", "player_policy", "enemy_policy", "domination", "steady", "tuning")
        return tuple(r1_exp[0].get(k, "") for k in cfg_keys) == tuple(r2_exp[0].get(k, "") for k in cfg_keys)
    return False


def compute_observatory_diff(
    baseline_dirs: Sequence[Union[Path, str]],
    candidate_dirs: Sequence[Union[Path, str]],
    seat: Optional[int] = None,
) -> Dict[str, Any]:
    """Non-blocking Multi-Seed Gameplay Telemetry Observatory diff (distribution & phase-space comparison without pass/fail gates)."""
    base_runs = [experience_metrics(Path(d), seat=seat) for d in baseline_dirs]
    cand_runs = [experience_metrics(Path(d), seat=seat) for d in candidate_dirs]

    tracked_keys = (
        "final_cities",
        "seat_city_gains",
        "seat_city_losses",
        "tactical_entropy",
        "ludii_drama",
        "swing_volatility",
        "surge_territorial_coupling",
        "decisive_breakthrough_rate",
        "all_belligerent_idle_ratio",
        "delegation_offload_ratio",
        "human_apt_median",
        "high_leverage_decision_ratio",
    )

    def _dist(vals: Sequence[float]) -> Optional[Dict[str, float]]:
        if not vals:
            return None
        return {
            "n": len(vals),
            "mean": float(statistics.mean(vals)),
            "median": float(statistics.median(vals)),
            "min": float(min(vals)),
            "max": float(max(vals)),
            "stdev": float(statistics.stdev(vals)) if len(vals) >= 2 else 0.0,
        }

    distributions: Dict[str, Any] = {}
    for key in tracked_keys:
        b_vals = [float(r[key]) for r in base_runs if r.get(key) is not None]
        c_vals = [float(r[key]) for r in cand_runs if r.get(key) is not None]
        b_d = _dist(b_vals)
        c_d = _dist(c_vals)
        distributions[key] = {
            "baseline": b_d,
            "candidate": c_d,
            "delta_mean": (c_d["mean"] - b_d["mean"]) if (b_d and c_d) else None,
            "delta_median": (c_d["median"] - b_d["median"]) if (b_d and c_d) else None,
        }

    base_rep = compute_replayability_metrics(baseline_dirs, seat=seat) if len(baseline_dirs) >= 2 else None
    cand_rep = compute_replayability_metrics(candidate_dirs, seat=seat) if len(candidate_dirs) >= 2 else None

    return {
        "schema": "ew4_telemetry_observatory_diff_v1",
        "mode": "non_blocking_distribution_telemetry",
        "precision_mode": "float64_unrounded",
        "baseline_runs": len(base_runs),
        "candidate_runs": len(cand_runs),
        "metric_distributions": distributions,
        "replayability_phase_shift": {
            "baseline_global_city_jaccard": base_rep["global_captured_city_jaccard_distance"] if base_rep else None,
            "candidate_global_city_jaccard": cand_rep["global_captured_city_jaccard_distance"] if cand_rep else None,
            "baseline_doctrine_retention": base_rep["doctrine_entropy_retention_ratio"] if base_rep else None,
            "candidate_doctrine_retention": cand_rep["doctrine_entropy_retention_ratio"] if cand_rep else None,
        },
    }


def _write_tsv(path: Path, header: Sequence[str], rows: Sequence[Sequence[Any]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8", newline="") as fh:
        w = csv.writer(fh, delimiter="\t")
        w.writerow(header)
        w.writerows(rows)


def _make_synthetic_case(
    folder: Path,
    *,
    seat: int = 0,
    seed: int = 1805,
    n_rounds: int = 30,
    wave4: bool = True,
    ping_pong: bool = False,
    comeback: bool = True,
    with_narrative: bool = True,
) -> Path:
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "final.ew4save").write_bytes(b"EW4SYNTH")
    (folder / "steps.txt").write_text(str(n_rounds * 20) + "\n", encoding="utf-8")

    _write_tsv(
        folder / "experiment.tsv",
        ["scenario", "seat", "seed", "player_policy", "enemy_policy", "domination", "steady", "observation_rounds", "content", "tuning"],
        [["world1805-theater.btl", seat, seed, "enhanced", "enhanced", 0, 1, n_rounds, "synth", "standard"]],
    )
    _write_tsv(
        folder / "timing.tsv",
        ["round", "planning_ticks", "planning_p95_us", "settlements", "settle_p95_us", "elapsed_ms"],
        [[r, 100, 10000, 50, 8000, 2000] for r in range(1, n_rounds + 1)],
    )

    # Build round snapshots for 2 countries (seat 0 vs seat 1)
    round_rows = []
    city_rows = []
    cmd_rows = []
    tm_rows = []
    step = 1
    cum_kills_0 = 0
    cum_kills_1 = 0
    c0, c1 = 10, 10
    tile_cursor = 5000
    pp_owner = 0

    for r in range(1, n_rounds + 2):
        gains_0 = losses_0 = gains_1 = losses_1 = 0
        rem_0 = rem_1 = 0
        if r > 1:
            if ping_pong:
                nxt_owner = 1 - pp_owner
                city_rows.append([r - 1, 5001, pp_owner, nxt_owner, max(1, r - 2), step])
                if nxt_owner == 0:
                    c0 += 1
                    c1 -= 1
                    gains_0 = losses_1 = 1
                    rem_1 = 3
                    cum_kills_0 += 3
                else:
                    c0 -= 1
                    c1 += 1
                    losses_0 = gains_1 = 1
                    rem_0 = 3
                    cum_kills_1 += 3
                pp_owner = nxt_owner
            elif comeback:
                # Seat 0 falls behind in enemy offensive waves (R3-4, R8-10), then surges back (R15-17, R21-23, R27-29)!
                if r in (3, 4, 8, 9, 10):
                    c0 -= 1
                    c1 += 1
                    losses_0 = gains_1 = 1
                    rem_0 = 4
                    cum_kills_1 += 4
                    t_id = tile_cursor
                    tile_cursor += 1
                    city_rows.append([r - 1, t_id, 0, 1, 1, step])
                elif r in (15, 16, 17, 21, 22, 23, 27, 28, 29):
                    c0 += 1
                    c1 -= 1
                    gains_0 = losses_1 = 1
                    rem_1 = 5
                    cum_kills_0 += 5
                    t_id = tile_cursor
                    tile_cursor += 1
                    city_rows.append([r - 1, t_id, 1, 0, max(1, r - 2), step])
            else:
                # Steady decisive advance
                if r % 3 == 0:
                    c0 += 1
                    c1 -= 1
                    gains_0 = losses_1 = 1
                    rem_1 = 3
                    cum_kills_0 += 3
                    t_id = tile_cursor
                    tile_cursor += 1
                    city_rows.append([r - 1, t_id, 1, 0, 1, step])

        str0 = max(100, c0 * 200)
        str1 = max(100, c1 * 200)
        round_rows.append([
            r, 0, "fra", 200 + 10 * r, 100 + 5 * r, 300, 100, c0, 2, 10, 2, str0, cum_kills_0, 2,
            gains_0, losses_0, 0, 6 + (r % 2), 6800 + (r % 3), 1, 0, 0, 0, 0, 1, rem_0, 0,
            -1, 0, -1, 0, -1, 0, -1,
        ])
        round_rows.append([
            r, 1, "gbr", 200 + 10 * r, 100 + 5 * r, 300, 100, c1, 2, 10, 2, str1, cum_kills_1, 2,
            gains_1, losses_1, 0, 9, 6900, 1, 0, 0, 0, 0, 1, rem_1, 0,
            -1, 0, -1, 0, -1, 0, -1,
        ])

        if r <= n_rounds:
            # Wave 4 theater-metrics with player_sector_units & delegated_units
            if wave4:
                tm_rows.append([r, 0, "fra", "continental_push", 2, 1, 6, 20, 10, 0, 0, 2, 2, 2, 4, 0, 4 if seat == 0 else 0, 6 if seat == 0 else 10])
                tm_rows.append([r, 1, "gbr", "maritime_flank", 2, 1, 9, 20, 10, 0, 0, 1, 2, 1, 4, 0, 5 if seat == 1 else 0, 5 if seat == 1 else 10])
                if seat not in (0, 1):
                    tm_rows.append([r, seat, "aus", "defensive_depth", 2, 1, 8, 20, 10, 0, 0, 1, 2, 1, 4, 0, 4, 6])
            else:
                tm_rows.append([r, 0, "fra", "continental_push", 2, 1, 6, 20, 10, 0, 0, 2, 2, 2, 4, 0])
                tm_rows.append([r, 1, "gbr", "maritime_flank", 2, 1, 9, 20, 10, 0, 0, 1, 2, 1, 4, 0])

            # Commands covering all 7 Wave 4 tactical classes + appropriate context flags + human vs delegated
            for idx_c, tc in enumerate(TACTICAL_CLASSES):
                flag = (
                    "adverse_odds|low_hp" if tc == "fighting_withdrawal"
                    else "fortified_target|city_fort" if tc == "siege_breach"
                    else "exposed_flank|multi_axis" if tc == "encirclement_flank"
                    else "frontline"
                )
                is_del = 1 if idx_c >= 5 else 0
                kind_str = ("attack" if idx_c < 4 else "move") if is_del == 0 else ("3" if idx_c == 5 else "1")
                if wave4:
                    cmd_rows.append([step, r, seat, kind_str, 6500 + idx_c, 6510 + idx_c, -1, -1, tc, flag, is_del])
                else:
                    cmd_rows.append([step, r, seat, kind_str, 6500 + idx_c, 6510 + idx_c, -1, -1])
                step += 1
            # One quiet rear move by human + end turn + enemy AI attack
            if wave4:
                cmd_rows.append([step, r, seat, "move", 6100, 6101, -1, -1, "none", "", 0])
                step += 1
                cmd_rows.append([step, r, seat, "end", -1, -1, -1, -1, "none", "", 0])
                step += 1
                cmd_rows.append([step, r, 1, "3", 7000, 7001, -1, -1, "focus_fire", "frontline", 1])
                step += 1
            else:
                cmd_rows.append([step, r, 0, "move", 6100, 6101, -1, -1])
                step += 1
                cmd_rows.append([step, r, 0, "end", -1, -1, -1, -1])
                step += 1
                cmd_rows.append([step, r, 1, "3", 7000, 7001, -1, -1])
                step += 1

    _write_tsv(
        folder / "rounds.tsv",
        [
            "round", "seat", "country", "gold", "industry", "food", "tiles", "cities", "ports",
            "units", "ships", "strength", "kills", "flags", "city_gains", "city_losses", "mission",
            "sector", "target", "issued", "depot_stock", "manufacturing", "in_transit", "equipped",
            "units_created", "units_removed", "defeated", "reserve_city", "reserve_unit", "reserve_tile",
            "expedition_transport", "transport_tile", "expedition_ship", "ship_tile",
        ],
        round_rows,
    )
    _write_tsv(folder / "cities.tsv", ["round", "tile", "previous_seat", "new_seat", "held_since", "step"], city_rows)
    if wave4:
        _write_tsv(
            folder / "commands.tsv",
            ["step", "round", "seat", "kind", "source", "target", "card", "offer", "tactical_class", "context_flags", "delegated"],
            cmd_rows,
        )
        _write_tsv(
            folder / "theater-metrics.tsv",
            [
                "round", "seat", "country", "doctrine", "directive_count", "assigned_reserves",
                "support_sector", "support_money", "support_industry", "isolated_units", "disrupted_cities",
                "honors_count", "diplomatic_events", "hegemony_controlled", "hegemony_total", "hegemony_hold",
                "player_sector_units", "delegated_units",
            ],
            tm_rows,
        )
    else:
        _write_tsv(
            folder / "commands.tsv",
            ["step", "round", "seat", "kind", "source", "target", "card", "offer"],
            cmd_rows,
        )
        _write_tsv(
            folder / "theater-metrics.tsv",
            [
                "round", "seat", "country", "doctrine", "directive_count", "assigned_reserves",
                "support_sector", "support_money", "support_industry", "isolated_units", "disrupted_cities",
                "honors_count", "diplomatic_events", "hegemony_controlled", "hegemony_total", "hegemony_hold",
            ],
            tm_rows,
        )

    if with_narrative:
        _write_tsv(
            folder / "merit-ledger.tsv",
            ["round", "country", "commander_id", "unit_identity", "kind", "target_tile", "merit_points", "fact_key", "sector", "opponent_country", "causal_parent_index"],
            [
                [3, 0, 101, 1001, "objective_captured", 5002, 50, "cap_5002", 6, 1, -1],
                [6, 0, 101, 1001, "force_preserved", 5003, 35, "wdr_5003", 6, 1, 0],
                [10, 0, 101, 1001, "major_victory", 5004, 80, "vic_5004", 6, 1, 1],
                [14, 0, 102, 1002, "force_preserved", 5005, 30, "wdr_5005", 7, 1, -1],
            ],
        )
        _write_tsv(
            folder / "honors.tsv",
            ["round", "country", "country_name", "commander_id", "award_id", "title", "provenance", "source_note", "fact_summary", "source_merit_indices"],
            [
                [11, 0, "fra", 101, "legion_d_honneur", "Legion of Honor", "historical", "source", "Led comeback", "0,1,2"],
                [15, 0, "fra", -1, "orig_unlinked", "Ceremonial", "game_original", "source", "No merit link", ""],
            ],
        )
        _write_tsv(
            folder / "diplomacy-events.tsv",
            ["round", "actor_a", "actor_b", "old_status", "new_status", "aid_money", "aid_industry", "reason"],
            [
                [2, 0, 1, "neutral", "war", 0, 0, "border_crisis"],
                [12, 0, 2, "allied", "allied", 40, 15, "coalition_relief_subsidy"],
            ],
        )
        _write_tsv(
            folder / "unit-lineage.tsv",
            ["unit_identity", "country", "army_type", "battles_fought", "cities_captured"],
            [
                [1001, 0, "guard_inf", 5, 2],
                [1002, 0, "hussar", 3, 0],
                [1003, 0, "militia", 1, 0],
            ],
        )
    return folder


def run_self_test() -> int:
    print("=== Running tools/world_endgame.py --self-test (All 9 Gameplay Dimensions) ===")

    with tempfile.TemporaryDirectory(prefix="ew4_9dim_test_") as tmp:
        root = Path(tmp)

        # 1. Dim 1 — Skill Trace: Perfect monotonic ladder vs Inverted ladder
        perfect_tiers = [
            (0, "T0_random", [{"seat": 0, "seed": s, "score": 100.0 + 10.0 * i} for i, s in enumerate(range(1805, 1813))]),
            (1, "T1_local", [{"seat": 0, "seed": s, "score": 250.0 + 10.0 * i} for i, s in enumerate(range(1805, 1813))]),
            (2, "T2_ply1", [{"seat": 0, "seed": s, "score": 450.0 + 10.0 * i} for i, s in enumerate(range(1805, 1813))]),
            (3, "T3_full", [{"seat": 0, "seed": s, "score": 700.0 + 10.0 * i} for i, s in enumerate(range(1805, 1813))]),
        ]
        st_perf = compute_skill_trace(perfect_tiers)
        assert st_perf["ols_slope_beta"] > 150.0, st_perf
        assert abs(st_perf["spearman_rho_skill"] - 1.0) < 1e-9, st_perf
        assert abs(st_perf["spearman_rho_tier_means"] - 1.0) < 1e-9, st_perf
        assert st_perf["monotonic_tier_means"] is True
        assert all(c["win_rate"] == 1.0 and c["wilcoxon_p_one_sided"] < 0.01 for c in st_perf["adjacent_comparisons"])

        inverted_tiers = [
            (0, "T0_random", [{"seat": 0, "seed": s, "score": 700.0 + 5.0 * i} for i, s in enumerate(range(1805, 1813))]),
            (1, "T1_local", [{"seat": 0, "seed": s, "score": 400.0 + 5.0 * i} for i, s in enumerate(range(1805, 1813))]),
            (2, "T2_full", [{"seat": 0, "seed": s, "score": 100.0 + 5.0 * i} for i, s in enumerate(range(1805, 1813))]),
        ]
        st_inv = compute_skill_trace(inverted_tiers)
        assert st_inv["ols_slope_beta"] < -200.0, st_inv
        assert abs(st_inv["spearman_rho_skill"] - (-1.0)) < 1e-9, st_inv
        assert st_inv["monotonic_tier_means"] is False
        assert st_inv["top_vs_bottom"]["win_rate"] == 0.0
        print(
            f"[PASS] Dim 1 Skill Trace: perfect(beta={st_perf['ols_slope_beta']}, rho={st_perf['spearman_rho_skill']}, "
            f"p={st_perf['top_vs_bottom']['wilcoxon_p_one_sided']}) vs inverted(beta={st_inv['ols_slope_beta']}, rho={st_inv['spearman_rho_skill']})"
        )

        # 2. Dims 2, 3, 4, 8, 9 on synthetic Wave 4 decisive comeback vs ping-pong + legacy fallback
        decisive_dir = _make_synthetic_case(root / "synth_decisive_w4", wave4=True, ping_pong=False, comeback=True, with_narrative=True)
        pingpong_dir = _make_synthetic_case(root / "synth_pingpong_w4", wave4=True, ping_pong=True, comeback=True, with_narrative=False)
        legacy_dir = _make_synthetic_case(root / "synth_legacy", wave4=False, ping_pong=False, comeback=False, with_narrative=False)

        m_dec = experience_metrics(decisive_dir, seat=0)
        m_pp = experience_metrics(pingpong_dir, seat=0)
        m_leg = experience_metrics(legacy_dir, seat=0)

        # Dim 2 checks
        assert m_dec["tactical_schema"] == "wave4"
        assert m_dec["tactical_entropy"] > 0.95, m_dec["tactical_entropy"]
        assert m_dec["dead_tactic_rate"] == 0.0
        assert m_dec["tactical_appropriateness"]["withdrawal_adverse_rate"] == 1.0
        assert m_dec["tactical_appropriateness"]["siege_fortified_rate"] == 1.0
        assert m_dec["tactical_appropriateness"]["encirclement_exposed_rate"] == 1.0
        assert m_leg["tactical_schema"] == "legacy"
        assert m_leg["tactical_appropriateness"]["overall_appropriateness"] is None
        print(
            f"[PASS] Dim 2 Tactical Diversity: wave4(H={m_dec['tactical_entropy']}, dead={m_dec['dead_tactic_rate']}, "
            f"app={m_dec['tactical_appropriateness']['overall_appropriateness']}) | legacy(H={m_leg['tactical_entropy']})"
        )

        # Dim 3 checks
        assert m_dec["ludii_drama"] > 0.25 and m_dec["max_comeback_deficit"] > 0.15, m_dec
        assert m_dec["lead_changes_per_30r"] >= 1.0
        assert m_dec["swing_volatility"] > 0.0
        assert m_dec["surge_territorial_coupling"] > 0.30, m_dec["surge_territorial_coupling"]
        assert m_leg["ludii_drama"] == 0.0 and m_leg["max_comeback_deficit"] == 0.0
        print(
            f"[PASS] Dim 3 Tension/Drama: comeback(drama={m_dec['ludii_drama']}, deficit={m_dec['max_comeback_deficit']}, "
            f"flips/30r={m_dec['lead_changes_per_30r']}, r_surge={m_dec['surge_territorial_coupling']}) | wire-to-wire(drama={m_leg['ludii_drama']})"
        )

        # Dim 4 checks: decisive breakthrough (1.0) vs pure ping-pong (<= 0.1)
        assert m_dec["decisive_breakthrough_rate"] == 1.0, m_dec["decisive_breakthrough_rate"]
        assert m_pp["decisive_breakthrough_rate"] <= 0.10, m_pp["decisive_breakthrough_rate"]
        assert m_dec["late_choke_ratio"] is not None and m_dec["late_choke_ratio"] > 0.5
        print(
            f"[PASS] Dim 4 War Pacing: decisive_breakthrough={m_dec['decisive_breakthrough_rate']} vs "
            f"ping_pong={m_pp['decisive_breakthrough_rate']} | late_choke={m_dec['late_choke_ratio']}"
        )

        # Dim 8 checks: causal arc linkage, career arcs, force_preserved, diplomacy consequence, veteran lineages
        assert m_dec["narrative_telemetry_present"] is True
        assert abs(m_dec["causal_arc_continuity"] - 0.5) < 1e-6, m_dec["causal_arc_continuity"]
        assert m_dec["commander_career_arcs"] == 1
        assert m_dec["force_preserved_events"] == 2
        assert m_dec["diplomatic_consequence_rate"] == 1.0
        assert m_dec["veteran_regiment_lineages"] == 2
        assert m_leg["narrative_telemetry_present"] is False
        assert m_leg["causal_arc_continuity"] is None and m_leg["commander_career_arcs"] == 0
        print(
            f"[PASS] Dim 8 Emergent Narrative: continuity={m_dec['causal_arc_continuity']}, "
            f"arcs={m_dec['commander_career_arcs']}, preserved={m_dec['force_preserved_events']}, "
            f"dip_conseq={m_dec['diplomatic_consequence_rate']}, veterans={m_dec['veteran_regiment_lineages']}"
        )

        # Dim 9 checks: delegation offload (6 / (4+6) = 0.60), APT, HLDR
        assert m_dec["delegation_source"] == "theater_metrics"
        assert abs(m_dec["delegation_offload_ratio"] - 0.60) < 1e-6, m_dec["delegation_offload_ratio"]
        assert m_dec["human_apt_median"] == 6.0 and m_dec["human_apt_p95"] == 6.0
        assert abs(m_dec["high_leverage_decision_ratio"] - (5.0 / 6.0)) < 1e-3, m_dec["high_leverage_decision_ratio"]
        assert m_leg["delegation_source"] == "commands_fallback"
        print(
            f"[PASS] Dim 9 Cognitive Load: offload={m_dec['delegation_offload_ratio']} ({m_dec['delegation_source']}), "
            f"APT med/p95={m_dec['human_apt_median']}/{m_dec['human_apt_p95']}, HLDR={m_dec['high_leverage_decision_ratio']}"
        )

        # 3. Dim 5 — Counterfactual Agency: 4/4 Pareto Frontier vs 1/4 No-Brainer
        pareto_full_rows = [
            {"decision_id": "d1", "option": "push", "owned_cities": "1,2,3,4", "front_tiles": "10,11", "final_strength": 1500, "econ_score": 400, "axis_territory": 9, "axis_force": 5, "axis_economy": 4, "axis_coalition": 3},
            {"decision_id": "d1", "option": "defend", "owned_cities": "1,2", "front_tiles": "20,21", "final_strength": 2400, "econ_score": 600, "axis_territory": 4, "axis_force": 10, "axis_economy": 6, "axis_coalition": 5},
            {"decision_id": "d1", "option": "reform", "owned_cities": "1,5", "front_tiles": "30,31", "final_strength": 1700, "econ_score": 1100, "axis_territory": 5, "axis_force": 6, "axis_economy": 10, "axis_coalition": 4},
            {"decision_id": "d1", "option": "coalition", "owned_cities": "1,6", "front_tiles": "40,41", "final_strength": 1600, "econ_score": 550, "axis_territory": 5, "axis_force": 6, "axis_economy": 5, "axis_coalition": 10},
        ]
        ag_full = compute_agency_metrics(pareto_full_rows)
        assert ag_full["pareto_non_dominance_ratio"] == 1.0 and ag_full["no_brainer_rate"] == 0.0
        assert ag_full["cdd_composite"] > 0.40

        nobrainer_tsv = root / "nobrainer.tsv"
        _write_tsv(
            nobrainer_tsv,
            ["decision_id", "option", "owned_cities", "front_tiles", "final_strength", "econ_score", "axis_territory", "axis_force", "axis_economy", "axis_coalition"],
            [
                ["d2", "dominant", "1,2,3,4", "10,11", 2500, 1200, 10, 10, 10, 10],
                ["d2", "weak_a", "1,2", "10,12", 1400, 500, 5, 6, 4, 5],
                ["d2", "weak_b", "1,3", "10,13", 1300, 450, 4, 5, 5, 4],
                ["d2", "weak_c", "1", "10,14", 1200, 400, 3, 4, 3, 3],
            ],
        )
        ag_nb = compute_agency_metrics(nobrainer_tsv)
        assert abs(ag_nb["pareto_non_dominance_ratio"] - 0.25) < 1e-6 and ag_nb["no_brainer_rate"] == 1.0
        print(
            f"[PASS] Dim 5 Agency: 4/4 Pareto(ratio={ag_full['pareto_non_dominance_ratio']}, CDD={ag_full['cdd_composite']}, "
            f"opp_cost={ag_full['mean_opportunity_cost']}) vs 1/4 No-Brainer(ratio={ag_nb['pareto_non_dominance_ratio']}, nb_rate={ag_nb['no_brainer_rate']})"
        )

        # 4. Dim 6 — Blunder Recovery Elasticity R_rec
        br_good = compute_blunder_recovery_metrics(
            {"seat": 0, "seed": "1805", "score": 1000.0, "final_cities": 30, "power_curve": [2500, 2800, 3200]},
            {"seat": 0, "seed": "1805", "score": 400.0, "final_cities": 18, "power_curve": [2500, 1800, 1900]},
            {"seat": 0, "seed": "1805", "score": 820.0, "final_cities": 27, "power_curve": [2500, 1800, 2900]},
            seat=0,
        )
        assert abs(br_good["recovery_elasticity"] - 0.70) < 1e-6, br_good
        br_snowball = compute_blunder_recovery_metrics(
            {"seat": 0, "seed": "1805", "score": 1000.0, "final_cities": 30},
            {"seat": 0, "seed": "1805", "score": 400.0, "final_cities": 18},
            {"seat": 0, "seed": "1805", "score": 400.0, "final_cities": 18},
            seat=0,
        )
        assert br_snowball["recovery_elasticity"] == 0.0
        br_offset = compute_blunder_recovery_metrics(
            {"seat": 0, "seed": "1806", "score": 362.2, "final_cities": 28, "power_by_round": {8: 430.0, 11: 420.0}},
            {"seat": 0, "seed": "1806", "score": 602.9, "final_cities": 29, "power_by_round": {8: 323.55, 11: 343.35}},
            {"seat": 0, "seed": "1806", "score": 1050.95, "final_cities": 33, "power_by_round": {8: 323.55, 11: 500.0}},
            seat=0,
        )
        assert abs(br_offset["recovery_elasticity"] - (448.05 / 106.45)) < 1e-12, br_offset
        assert br_offset["shared_rounds"] == [8, 11] and br_offset["max_gap_round"] == 8, br_offset
        assert abs(br_offset["transient_gap"] - 106.45) < 1e-12 and "8" in br_offset["clean_power_by_round"], br_offset
        br_cross_seed = compute_blunder_recovery_metrics(
            {"seat": 0, "seed": "1815", "score": 491.8, "final_cities": 29},
            {"seat": 0, "seed": "1815", "score": -1139.7, "final_cities": 14},
            {"seat": 0, "seed": "1806", "score": 1050.95, "final_cities": 33},
            seat=0,
            expected_seed=1815,
        )
        assert br_cross_seed.get("triplet_valid") is False and br_cross_seed["recovery_elasticity"] is None, br_cross_seed
        br_dup_batch = run_batch_metrics({
            "seat": 0,
            "blunder_recovery": [
                {
                    "seed": 1805,
                    "clean_dir": {"seat": 0, "seed": "1805", "score": 1000.0, "final_cities": 30},
                    "blunder_local_dir": {"seat": 0, "seed": "1805", "score": 400.0, "final_cities": 18},
                    "blunder_enhanced_dir": {"seat": 0, "seed": "1805", "score": 820.0, "final_cities": 27},
                },
                {
                    "seed": 1805,
                    "clean_dir": {"seat": 0, "seed": "1805", "score": 1000.0, "final_cities": 30},
                    "blunder_local_dir": {"seat": 0, "seed": "1805", "score": 400.0, "final_cities": 18},
                    "blunder_enhanced_dir": {"seat": 0, "seed": "1805", "score": 820.0, "final_cities": 27},
                },
            ],
        })["blunder_recovery"]
        assert br_dup_batch.get("triplet_valid") is False and br_dup_batch["transient_alignment"] == "duplicate_campaign_identity", br_dup_batch
        assert br_dup_batch["mean_recovery_elasticity"] is None, br_dup_batch
        obs_diff = compute_observatory_diff([pingpong_dir], [decisive_dir], seat=0)
        assert obs_diff["mode"] == "non_blocking_distribution_telemetry"
        assert obs_diff["metric_distributions"]["decisive_breakthrough_rate"]["delta_mean"] > 0.8

        # Wave 32 checks: declared skill-trace seed drop & cross-seat same-seed replayability cohort
        st_drop_whole = run_batch_metrics({
            "skill_trace": {
                "seat": 0,
                "seeds": [1805, 1806, 1807],
                "tiers": [
                    {"tier_idx": 0, "tier_name": "T0", "case_dirs": [{"seat": 0, "seed": "1805", "score": 100.0}, {"seat": 0, "seed": "1806", "score": 100.0}]},
                    {"tier_idx": 1, "tier_name": "T1", "case_dirs": [{"seat": 0, "seed": "1805", "score": 200.0}, {"seat": 0, "seed": "1806", "score": 200.0}]},
                ],
            }
        })["skill_trace"]
        assert st_drop_whole.get("cohort_valid") is False and st_drop_whole["top_vs_bottom"]["win_rate"] is None, st_drop_whole
        st_drop_top = compute_skill_trace([
            (0, "T0", [{"seat": 0, "seed": "1805", "score": 100.0}, {"seat": 0, "seed": "1806", "score": 300.0}]),
            (1, "T1", [{"seat": 0, "seed": "1805", "score": 200.0}]),
        ])
        assert st_drop_top.get("cohort_valid") is False and st_drop_top["top_vs_bottom"]["win_rate"] is None, st_drop_top
        seat2_same_seed = _make_synthetic_case(root / "seat2_1805", seat=2, seed=1805, n_rounds=6)
        seat0_same_seed = _make_synthetic_case(root / "seat0_1805", seat=0, seed=1805, n_rounds=6)
        rep_cross_seat = compute_replayability_metrics([seat0_same_seed, seat2_same_seed])
        assert rep_cross_seat.get("cohort_valid") is False and rep_cross_seat["n_seeds"] == 1 and rep_cross_seat["seat"] is None, rep_cross_seat
        assert rep_cross_seat["focal_captured_city_jaccard_distance"] is None, rep_cross_seat

        # Wave 33 checks: missing cities.tsv, partial theater-metrics.tsv, missing experiment.tsv sidecars, and deterministic JSD
        w33_s1 = _make_synthetic_case(root / "w33_fra_s1805_12r", seat=0, seed=1805, n_rounds=12)
        w33_s2 = _make_synthetic_case(root / "w33_fra_s1807_12r", seat=0, seed=1807, n_rounds=12)
        (w33_s2 / "theater-metrics.tsv").write_text(
            (w33_s2 / "theater-metrics.tsv").read_text(encoding="utf-8").replace("continental_push", "defensive_depth"),
            encoding="utf-8",
        )
        (w33_s2 / "cities.tsv").unlink()
        rep_no_cities = compute_replayability_metrics([w33_s1, w33_s2])
        assert rep_no_cities["focal_captured_city_jaccard_distance"] is None and rep_no_cities["global_city_milestone_levenshtein"] is None
        assert rep_no_cities["doctrine_entropy_retention_ratio"] == 1.0, rep_no_cities
        em_no_cities = experience_metrics(w33_s2, seat=0)
        assert em_no_cities["decisive_breakthrough_rate"] is None and em_no_cities["tactical_entropy"] > 0.90

        w33_s3 = _make_synthetic_case(root / "w33_fra_s1806_12r", seat=0, seed=1806, n_rounds=12)
        (w33_s3 / "theater-metrics.tsv").unlink()
        rep_part_tm = compute_replayability_metrics([w33_s1, w33_s3])
        assert rep_part_tm["doctrine_entropy_retention_ratio"] is None, rep_part_tm
        assert rep_part_tm["entropy_retention_curve"]["R12"]["mean_doctrine_entropy_bits"] is None
        assert rep_part_tm["entropy_retention_curve"]["R12"]["diverse_doctrine_nations"] is None

        w33_noexp_fra = _make_synthetic_case(root / "unseen_fra_s1830_16r", seat=0, seed=1830, n_rounds=6)
        w33_noexp_aus = _make_synthetic_case(root / "unseen_aus_s1830_16r", seat=2, seed=1830, n_rounds=6)
        (w33_noexp_fra / "experiment.tsv").unlink()
        (w33_noexp_aus / "experiment.tsv").unlink()
        rep_noexp = compute_replayability_metrics([w33_noexp_fra, w33_noexp_aus], seat=0)
        assert rep_noexp.get("cohort_valid") is False and rep_noexp["n_seeds"] == 1 and rep_noexp["n_seats"] == 2, rep_noexp
        assert len(rep_noexp["missing_experiment_dirs"]) == 2, rep_noexp

        # Wave 34 checks: missing rounds.tsv in --metrics, stale endgame.json city_transfers ignored, renamed no-exp seed recovery
        w34_norounds = _make_synthetic_case(root / "w34_fra_norounds", seat=0, seed=1807, n_rounds=12)
        (w34_norounds / "rounds.tsv").unlink()
        em_norounds = experience_metrics(w34_norounds, seat=0)
        assert em_norounds["initial_cities"] is None and em_norounds["ludii_drama"] is None, em_norounds
        assert em_norounds["city_transfers_window"] is not None and em_norounds["tactical_entropy"] > 0.90, em_norounds
        (w33_s2 / "endgame.json").write_text(json.dumps({"city_transfers": 999, "player_won": False}), encoding="utf-8")
        assert experience_metrics(w33_s2, seat=0)["city_transfers_window"] is None
        (w33_s1 / "endgame.json").write_text(json.dumps({"city_transfers": 999, "player_won": False}), encoding="utf-8")
        assert experience_metrics(w33_s1, seat=0)["city_transfers_window"] != 999
        w34_ren_a = _make_synthetic_case(root / "run_a", seat=0, seed=1830, n_rounds=8)
        w34_ren_b = _make_synthetic_case(root / "run_b", seat=2, seed=1830, n_rounds=8)
        z_1830 = 1830 ^ 0x517CC1B727220A95
        z_1830 = ((z_1830 ^ (z_1830 >> 30)) * 0xBF58476D1CE4E5B9) & ((1 << 64) - 1)
        z_1830 = ((z_1830 ^ (z_1830 >> 27)) * 0x94D049BB133111EB) & ((1 << 64) - 1)
        z_1830 = (z_1830 ^ (z_1830 >> 31)) & ((1 << 64) - 1)
        sr_1830 = (z_1830 + 51 * 0x9E3779B97F4A7C15) & ((1 << 64) - 1)
        synth_init_save = b"EW4CPPS\x00" + b"\x00" * 40 + struct.pack("<QQ", 1830, sr_1830) + b"\x00" * 24
        (w34_ren_a / "initial.ew4save").write_bytes(synth_init_save)
        (w34_ren_b / "initial.ew4save").write_bytes(synth_init_save)
        (w34_ren_a / "experiment.tsv").unlink()
        (w34_ren_b / "experiment.tsv").unlink()
        rep_ren = compute_replayability_metrics([w34_ren_a, w34_ren_b], seat=0)
        assert rep_ren["cohort_valid"] is False and rep_ren["n_seeds"] == 1 and rep_ren["distinct_seeds"] == ["1830"] and len(rep_ren["missing_experiment_dirs"]) == 2, rep_ren

        # Wave 35 checks: W34-1 inherited seat vs CLI --seat, W34-2 transplanted sidecar, W34-4 null theater counters
        em_notm = experience_metrics(w33_s3, seat=0)
        assert (
            em_notm["directive_rounds"] is None
            and em_notm["reserve_assignment_rounds"] is None
            and em_notm["support_grant_rounds"] is None
            and em_notm["opening_doctrine"] is None
        ), em_notm
        (w34_ren_a / "experiment.tsv").write_text("scenario\tseat\tseed\nworld1805-theater.btl\t0\t1830\n", encoding="utf-8")
        (w34_ren_b / "experiment.tsv").write_text("scenario\tseat\tseed\nworld1805-theater.btl\t0\t1831\n", encoding="utf-8")
        rep_stale_sidecar = compute_replayability_metrics([w34_ren_a, w34_ren_b], seat=0)
        assert (
            rep_stale_sidecar["cohort_valid"] is False
            and rep_stale_sidecar["n_seeds"] == 1
            and rep_stale_sidecar["n_seats"] == 2
            and len(rep_stale_sidecar.get("conflicting_experiment_dirs") or []) == 1
        ), rep_stale_sidecar
        br_inherit_conflict = run_batch_metrics(
            {
                "seat": 4,
                "blunder_recovery": [
                    {
                        "seed": 1805,
                        "clean_dir": str(w33_s1),
                        "blunder_local_dir": str(w33_s1),
                        "blunder_enhanced_dir": str(w33_s1),
                    }
                ],
            },
            cli_seat=0,
        )["blunder_recovery"]
        assert br_inherit_conflict["triplet_valid"] is False and br_inherit_conflict["mean_recovery_elasticity"] is None, br_inherit_conflict
        for bad_exp_spec in (
            {"seat": 0, "experience_runs": [{"dir": str(w33_s1), "seat": 0}]},
            {"seat": 0, "experience_runs": [str(w33_s1)]},
        ):
            try:
                run_batch_metrics(bad_exp_spec, cli_seat=2)
                raise AssertionError("Expected ValueError on conflicting experience_runs CLI --seat")
            except ValueError:
                pass
        # Wave 36 check (W35-4): missing experiment.tsv yields null scenario & vienna_first_loss_round instead of guessing v3 tile 6809
        w36_scen = _make_synthetic_case(root / "w36_scen_transfer", seat=0, seed=1805, n_rounds=6)
        (w36_scen / "experiment.tsv").write_text("scenario\tseat\tseed\nworld1805-theater.btl\t0\t1805\n", encoding="utf-8")
        (w36_scen / "cities.tsv").write_text("round\ttile\tprevious_seat\tnew_seat\n21\t6811\t2\t0\n", encoding="utf-8")
        em_w36_with = experience_metrics(w36_scen)
        assert em_w36_with["scenario"] == "world1805-theater.btl" and em_w36_with["vienna_first_loss_round"] == 21, em_w36_with
        (w36_scen / "experiment.tsv").unlink()
        em_w36_noexp = experience_metrics(w36_scen, seat=0)
        assert em_w36_noexp["scenario"] is None and em_w36_noexp["vienna_first_loss_round"] is None, em_w36_noexp
        # Wave 37 check (W36-3 / W36-4): copied identical campaign in experience_runs rejected; distinct paired tuning accepted
        w37_dup_a = _make_synthetic_case(root / "w37_dup_a", seat=0, seed=1805, n_rounds=6)
        w37_dup_b = _make_synthetic_case(root / "w37_dup_b", seat=0, seed=1805, n_rounds=6)
        try:
            run_batch_metrics({"experience_runs": [str(w37_dup_a), str(w37_dup_b)]})
            raise AssertionError("Expected ValueError on copied duplicate campaign in experience_runs")
        except ValueError as exc_dup:
            assert "Duplicate" in str(exc_dup), exc_dup
        # Wave 38 check (W37-3): CRLF vs LF line-ending conversion on commands.tsv still caught as duplicate
        (w37_dup_b / "commands.tsv").write_bytes((w37_dup_a / "commands.tsv").read_bytes().replace(b"\r\n", b"\n").replace(b"\n", b"\r\n"))
        (w37_dup_a / "commands.tsv").write_bytes((w37_dup_a / "commands.tsv").read_bytes().replace(b"\r\n", b"\n"))
        assert (w37_dup_a / "commands.tsv").read_bytes() != (w37_dup_b / "commands.tsv").read_bytes()
        try:
            run_batch_metrics({"experience_runs": [str(w37_dup_a), str(w37_dup_b)]})
            raise AssertionError("Expected ValueError on CRLF/LF duplicate campaign in experience_runs")
        except ValueError as exc_crlf:
            assert "Duplicate" in str(exc_crlf), exc_crlf
        w37_pair_b = _make_synthetic_case(root / "w37_pair_b", seat=0, seed=1805, n_rounds=6)
        (w37_pair_b / "experiment.tsv").write_text(
            (w37_pair_b / "experiment.tsv").read_text(encoding="utf-8").replace("\tstandard\n", "\tseat-ablate-joint-tree=0\n"),
            encoding="utf-8",
        )
        with (w37_pair_b / "commands.tsv").open("a", encoding="utf-8") as cf_w37:
            cf_w37.write("999\t1\t0\tattack\t6500\t6510\t-1\t-1\tfocus_fire\tfrontline\t0\n")
        res_w37_pair = run_batch_metrics({"experience_runs": [str(w37_dup_a), str(w37_pair_b)]})
        assert len(res_w37_pair["experience_runs"]) == 2

        # Wave 39 W38-4: UTF-8 BOM on commands.tsv / experiment.tsv still decodes identically & rejects duplicate
        w38_bom_b = _make_synthetic_case(root / "w38_bom_b", seat=0, seed=1805, n_rounds=6)
        for bom_fn in ("commands.tsv", "experiment.tsv"):
            raw_bf = (w38_bom_b / bom_fn).read_bytes()
            (w38_bom_b / bom_fn).write_bytes(b"\xef\xbb\xbf" + raw_bf)
        assert list(records(w37_dup_a / "commands.tsv")) == list(records(w38_bom_b / "commands.tsv"))
        assert _same_campaign_observation(w37_dup_a, w38_bom_b)
        try:
            run_batch_metrics({"experience_runs": [str(w37_dup_a), str(w38_bom_b)]})
            raise AssertionError("Expected UTF-8 BOM duplicate experience_runs to raise ValueError")
        except ValueError as exc_bom:
            assert "Duplicate" in str(exc_bom), exc_bom
        print(
            f"[PASS] Dim 6 Blunder Recovery: recoverable R_rec={br_good['recovery_elasticity']} vs "
            f"unrecoverable snowball R_rec={br_snowball['recovery_elasticity']} | common_round={br_offset['recovery_elasticity']:.6f}"
        )

    # 5. Real R7 Verification (Prussia R121 stalemate + 10-seed replayability!)
    if DEFAULT_R7_PRUSSIA_STALEMATE.is_dir():
        m_pru = experience_metrics(DEFAULT_R7_PRUSSIA_STALEMATE, seat=6)
        assert m_pru["played_rounds"] == 120
        assert m_pru["longest_rounds_without_city_loss"] >= 50, m_pru["longest_rounds_without_city_loss"]
        assert m_pru["late_choke_ratio"] is not None and m_pru["late_choke_ratio"] < 0.20, m_pru["late_choke_ratio"]
        assert m_pru["tactical_schema"] == "legacy"
        print(
            f"[PASS] Real R7 Prussia R121 Stalemate: longest_no_loss={m_pru['longest_rounds_without_city_loss']}, "
            f"late_choke={m_pru['late_choke_ratio']}, early/mid/late={m_pru['early_mid_late_transfer_rates']}, "
            f"breakthrough={m_pru['decisive_breakthrough_rate']}, all_idle={m_pru['all_belligerent_idle_ratio']}"
        )
    else:
        print(f"[SKIP] Prussia R121 dir not found: {DEFAULT_R7_PRUSSIA_STALEMATE}")

    if DEFAULT_V2_PRUSSIA_LONGGAME.is_dir():
        m_v2 = experience_metrics(DEFAULT_V2_PRUSSIA_LONGGAME, seat=6)
        assert m_v2["tactical_schema"] == "legacy"
        print(
            f"[PASS] Real v2 Prussia Longgame (R{m_v2['played_rounds']}): idle_ratio={m_v2['idle_non_prep_ratio']}, "
            f"late_choke={m_v2['late_choke_ratio']}, breakthrough={m_v2['decisive_breakthrough_rate']}, "
            f"drama={m_v2['ludii_drama']}, surge_r={m_v2['surge_territorial_coupling']}"
        )

    seed_dirs = [DEFAULT_R7_SEEDS_ROOT / f"seed_{s}" for s in range(1805, 1815)]
    if all(d.is_dir() for d in seed_dirs):
        rep = compute_replayability_metrics(seed_dirs, seat=0)
        assert rep["n_seeds"] == 10
        assert 0.0 < rep["focal_captured_city_jaccard_distance"] <= 1.0
        assert 0.0 < rep["global_city_milestone_levenshtein"] <= 1.0
        assert rep["doctrine_entropy_retention_ratio"] is not None and rep["doctrine_entropy_retention_ratio"] > 0.80
        print(
            f"[PASS] Real R7 10-Seed Replayability (1805..1814): "
            f"J_focal_city={rep['focal_captured_city_jaccard_distance']}, "
            f"J_global_city={rep['global_captured_city_jaccard_distance']}, "
            f"JSD_open={rep['opening_axis_jsd']}, Lev_global={rep['global_city_milestone_levenshtein']}, "
            f"doc_retention={rep['doctrine_entropy_retention_ratio']}"
        )
    else:
        print(f"[SKIP] R7 10-seed dir not found: {DEFAULT_R7_SEEDS_ROOT}")

    print("[PASS] ALL world_endgame.py --self-test checks PASSED!")
    return 0


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("observation", nargs="?", type=Path, help="Single observation directory")
    parser.add_argument("--window", default=50, type=int, help="Endgame trailing window in rounds")
    parser.add_argument("--metrics", action="store_true", help="Output 9-dimension experience_metrics JSON")
    parser.add_argument("--seat", default=None, type=int, help="Override focal seat for --metrics or batch modes")
    parser.add_argument("--batch-metrics", type=Path, default=None, help="JSON spec file for multi-run batch aggregators")
    parser.add_argument("--replayability", nargs="+", type=Path, default=None, help="Compute Dim 7 replayability across seed dirs")
    parser.add_argument("--agency", type=Path, default=None, help="Compute Dim 5 agency metrics from counterfactual TSV")
    parser.add_argument("--blunder-recovery", nargs=3, type=Path, metavar=("CLEAN", "LOCAL", "ENHANCED"), default=None,
                        help="Compute Dim 6 blunder recovery elasticity from (clean, blunder_local, blunder_enhanced) dirs")
    parser.add_argument("--observatory-diff", nargs="+", type=Path, default=None,
                        help="Baseline run directories for non-blocking multi-seed telemetry distribution comparison")
    parser.add_argument("--candidate-dirs", nargs="+", type=Path, default=None,
                        help="Candidate run directories paired with --observatory-diff")
    parser.add_argument("--self-test", action="store_true", help="Run synthetic + real-log self-test suite")
    args = parser.parse_args(argv)

    if args.self_test:
        return run_self_test()

    if args.observatory_diff is not None:
        if not args.candidate_dirs:
            parser.error("--observatory-diff requires --candidate-dirs")
        print(json.dumps(compute_observatory_diff(args.observatory_diff, args.candidate_dirs, seat=args.seat), indent=2))
        return 0

    if args.batch_metrics is not None:
        spec = json.loads(args.batch_metrics.read_text(encoding="utf-8-sig"))
        print(json.dumps(run_batch_metrics(spec, cli_seat=args.seat), indent=2))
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
