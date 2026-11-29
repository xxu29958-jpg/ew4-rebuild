"""Endgame save/snapshot verification and campaign record extraction."""
from __future__ import annotations

from collections import Counter
import csv
import hashlib
import json
from pathlib import Path
import struct
from typing import Any, Dict, List, Optional, Sequence, Union
import zlib

from .io_and_identity import (
    _folder_campaign_identity,
    _power_index,
    _safe_float,
    _safe_int,
    records,
    round,
)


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
    round_rows_all = list(records(folder / "rounds.tsv"))
    seats = {}
    for row in round_rows_all:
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
    if not seats or not _has_complete_terminal_country_snapshot(folder, round_rows_all, played_rounds=played):
        raise ValueError(f"Incomplete final country snapshot in {folder}")
    final_round = max(int(row["round"]) for row in seats.values())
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


def _decode_ew4save_summary(save_path: Path) -> Optional[Dict[str, Any]]:
    """Decode CRC-verified EW4CPPS save round and per-country terminal state."""
    if not save_path.is_file():
        return None
    try:
        b = save_path.read_bytes()
    except OSError:
        return None
    if len(b) < 24 or not b.startswith(b"EW4CPPS\x00"):
        return None
    ver, = struct.unpack_from("<I", b, 8)
    if ver < 1 or ver == 17 or ver > 28:
        return None
    end = len(b) - 4
    exp_crc, = struct.unpack_from("<I", b, end)
    if (zlib.crc32(memoryview(b)[:end]) & 0xFFFFFFFF) != exp_crc:
        return None
    u_from = struct.unpack_from
    try:
        gen, slen = u_from("<QI", b, 12)
        if gen == 0 or slen > 4096:
            return None
        content_id = b[24 : 24 + slen].decode("utf-8", errors="replace")
        o = 24 + slen
        _w, _h, n_tiles = u_from("<iiI", b, o)
        o += 12
        tile_ctype = [-1] * n_tiles
        tile_u_str = [0] * n_tiles
        tile_has_u = [False] * n_tiles
        unit_cnt: Dict[int, int] = {}
        unit_str: Dict[int, int] = {}
        for ti in range(n_tiles):
            if b[o] > 1:
                return None
            o += 9
            c_has = b[o]
            o += 1
            if c_has > 1:
                return None
            t_country = None
            if c_has:
                t_country, = u_from("<i", b, o)
                o += 4
            con_has = b[o]
            o += 1
            if con_has > 1:
                return None
            if con_has:
                ctype, = u_from("<i", b, o)
                if b[o + 12] > 1:
                    return None
                tile_ctype[ti] = ctype
                o += 29 if ver >= 25 else 17
            ins_has = b[o]
            o += 1
            if ins_has > 1:
                return None
            if ins_has:
                o += 4
            u_has = b[o]
            o += 1
            u_strength = 0
            if u_has > 1:
                return None
            if u_has:
                u_strength, = u_from("<i", b, o + 8)
                tile_has_u[ti] = True
                tile_u_str[ti] = u_strength
                o += 28
                cmd_has = b[o]
                o += 1
                if cmd_has > 1:
                    return None
                if cmd_has:
                    if b[o + 52] > 1:
                        return None
                    o += 57 + (8 if ver >= 2 else 0)
                    if ver >= 21:
                        tr_has = b[o]
                        o += 1
                        if tr_has > 1:
                            return None
                        if tr_has:
                            tsl, = u_from("<I", b, o + 4)
                            if tsl > 4096:
                                return None
                            o += 8 + tsl
                o += 57 + (2 if ver >= 10 else 0) + (4 if ver >= 12 else 0) + (4 if ver >= 18 else 0) + (12 if ver >= 19 else 0) + (4 if ver >= 26 else 0)
            o += 21
            if ver >= 19:
                if b[o] > 1:
                    return None
                o += 1
            g_country = None
            if ver >= 24:
                gh = b[o]
                o += 1
                if gh > 1:
                    return None
                if gh:
                    g_country, = u_from("<i", b, o)
                    o += 4
            if ver >= 25:
                o += 5
            if u_has:
                owner = g_country if g_country is not None else t_country
                if owner is not None:
                    unit_cnt[owner] = unit_cnt.get(owner, 0) + 1
                    unit_str[owner] = unit_str.get(owner, 0) + u_strength

        n_countries, = u_from("<I", b, o)
        o += 4
        countries: Dict[int, tuple[int, ...]] = {}
        tot_units = sum(unit_cnt.values())
        tot_str = sum(unit_str.values())
        human_seats: List[int] = []
        for _ in range(n_countries):
            cid, = u_from("<i", b, o)
            if b[o + 8] > 1:
                return None
            if b[o + 8] == 0:
                human_seats.append(cid)
            o += 17
            n_terr, = u_from("<I", b, o)
            o += 4
            cities = ports = t_units = t_str = 0
            if n_terr:
                terrs = u_from(f"<{n_terr}i", b, o)
                o += 4 * n_terr
                for tid in terrs:
                    ct = tile_ctype[tid]
                    if ct == 0:
                        cities += 1
                    elif ct == 3:
                        ports += 1
                    if tile_has_u[tid]:
                        t_units += 1
                        t_str += tile_u_str[tid]
            o += 6
            nsl, = u_from("<I", b, o)
            o += 4 + nsl
            kills = sum(u_from("<22i", b, o))
            o += 89
            money, ind, food = u_from("<iii", b, o)
            o += 219
            asl, = u_from("<I", b, o)
            o += 4 + asl + 92
            if ver >= 5:
                o += 1 + (32 if b[o] else 0)
            if ver >= 7:
                fl = b[o]
                o += 1
                if fl:
                    nhd, = u_from("<I", b, o)
                    o += 4 + 4 * nhd
            if ver >= 8:
                o += 1 + (4 if b[o] else 0)
            if ver >= 10:
                o += 1 + (4 if b[o] else 0)
            o += (4 if ver >= 13 else 0) + (28 if ver >= 11 else 0) + (12 if ver >= 15 else 0) + (16 if ver >= 16 else 0)
            if ver >= 19:
                nsb, = u_from("<I", b, o)
                o += 4 + 16 * nsb + 16
            if ver >= 20:
                ntd, = u_from("<I", b, o)
                o += 4
                for _ in range(ntd):
                    o += 40
                    nar, = u_from("<I", b, o)
                    o += 4 + 8 * nar
                    if ver >= 24:
                        nrd, = u_from("<I", b, o)
                        o += 4 + 12 * nrd + 4
            if ver >= 23:
                noc, = u_from("<I", b, o)
                c_stride = 24 + (15 if ver >= 26 else 0) + (8 if ver >= 28 else (2 if ver == 27 else 0))
                o += 4 + noc * c_stride
            if ver >= 21:
                o += 12
            if ver >= 26:
                nsp, = u_from("<I", b, o)
                o += 4 + 14 * nsp
            countries[cid] = (money, ind, food, n_terr, cities, ports, kills, unit_cnt.get(cid, 0), unit_str.get(cid, 0), t_units, t_str)

        next_unit_identity, = u_from("<Q", b, o)
        o += 8 + (4 if ver >= 10 else 0)
        if ver >= 12:
            ndep, = u_from("<I", b, o)
            o += 4 + 44 * ndep
            ncon, = u_from("<I", b, o)
            o += 4
            for _ in range(ncon):
                o += 24
                if ver >= 14:
                    nlr, = u_from("<I", b, o)
                    o += 4 + 4 * nlr + 1
        player_sec = -1
        city_ind = False
        if ver >= 18:
            player_sec, ngs = u_from("<iI", b, o)
            o += 8 + ngs + 1
        if ver >= 19:
            if b[o] > 1:
                return None
            city_ind = bool(b[o])
            o += 1
        ndev = nmer = nhon = None
        if ver >= 21:
            ndip, = u_from("<I", b, o)
            o += 4 + 48 * ndip
            ndev, = u_from("<I", b, o)
            o += 4
            for _ in range(ndev):
                o += 32
                rsl, = u_from("<I", b, o)
                o += 4 + rsl
            nmer, = u_from("<I", b, o)
            o += 4
            for _ in range(nmer):
                o += 32
                fsl, = u_from("<I", b, o)
                o += 4 + fsl + (12 if ver >= 26 else 0)
            nhon, = u_from("<I", b, o)
            o += 4
            for _ in range(nhon):
                for _ in range(2):
                    sl, = u_from("<I", b, o)
                    o += 4 + sl
                o += 4
                sl, = u_from("<I", b, o)
                o += 4 + sl + 12
                sl, = u_from("<I", b, o)
                o += 4 + sl
                if ver >= 26:
                    nsm, = u_from("<I", b, o)
                    o += 4 + 4 * nsm
        if ver >= 25:
            o += 1

        _gm, b_round, _rlim, _vmode = u_from("<iiii", b, o)
        o += 16
        pw_has = b[o]
        if pw_has > 1:
            return None
        pw_val = bool(b[o + 1]) if pw_has else None
        o += 1 + (1 if pw_has else 0)
        nev, = u_from("<I", b, o)
        o += 4
        for _ in range(nev):
            o += 24
            csl, = u_from("<I", b, o)
            o += 4 + csl + 1
        _cmed, ntav = u_from("<iI", b, o)
        o += 8 + 108 * ntav
        ncc = 0
        if ver >= 11:
            ncc, = u_from("<I", b, o)
            o += 4 + 4 * ncc
        if ver >= 22:
            o += 8
            nreq, = u_from("<I", b, o)
            o += 4 + 4 * nreq + 23
        o += 8
        for opt_sz in ([4] + ([4] if ver >= 3 else []) + ([16] if ver >= 4 else [])):
            fl = b[o]
            o += 1 + (opt_sz if fl else 0)
        o += 8
        if ver >= 2:
            ncr, = u_from("<I", b, o)
            o += 4 + 4 * ncr
            nrc, = u_from("<I", b, o)
            o += 4
            for _ in range(nrc):
                o += 57 + (8 if ver >= 2 else 0)
                if ver >= 21:
                    fl = b[o]
                    o += 1
                    if fl:
                        tsl, = u_from("<I", b, o + 4)
                        o += 8 + tsl
        o += 1 + (25 if b[o] else 0)
        o += 1 + (24 if b[o] else 0)
        br_s, = u_from("<Q", b, o + 16)
        sr_s = u_from("<Q", b, o + 24)[0] if ver >= 21 else None
        o += 16 + 8 + (8 if ver >= 21 else 0) + 132
        if ver >= 6:
            fl = b[o]
            o += 1
            if fl:
                nsh, = u_from("<I", b, o)
                o += 4 + 116 * nsh
        if ver >= 9:
            o += 1 + (12 if b[o] else 0)
        if o != end:
            return None
        w_scen = ("world1805-theater.btl" if (player_sec >= 0 or city_ind) else "world1805-v3.btl") if ncc > 0 else None
        return {"ver": ver, "round": b_round, "countries": countries, "tot_units": tot_units, "tot_str": tot_str, "next_unit_identity": next_unit_identity, "ndev": ndev, "nmer": nmer, "nhon": nhon, "player_won": pw_val, "human_seat": (human_seats[0] if len(human_seats) == 1 else None), "world_scenario": w_scen, "content_id": content_id, "domination": int(_vmode != 0), "battle_rng": br_s, "strategy_rng": sr_s}
    except (struct.error, IndexError):
        return None


def _decode_save_battle_round(save_path: Path) -> Optional[int]:
    """Decode state.battle.round from a CRC-verified EW4CPPS save file."""
    dec = _decode_ew4save_summary(save_path)
    return int(dec["round"]) if dec is not None else None


def _snapshot_matches_save(last_rows_by_seat: Dict[int, Dict[str, str]], final_snap_round: int, saved: Dict[str, Any]) -> bool:
    cs = saved["countries"]
    if final_snap_round != saved["round"] or set(last_rows_by_seat.keys()) != set(cs.keys()):
        return False
    if sum(_safe_int(r.get("units"), 0) for r in last_rows_by_seat.values()) > saved["tot_units"]:
        return False
    if sum(_safe_int(r.get("strength"), 0) for r in last_rows_by_seat.values()) > saved["tot_str"]:
        return False
    for s, r in last_rows_by_seat.items():
        exp = cs[s]
        got7 = (
            _safe_int(r.get("gold"), -1), _safe_int(r.get("industry"), -1), _safe_int(r.get("food"), -1),
            _safe_int(r.get("tiles"), -1), _safe_int(r.get("cities"), -1), _safe_int(r.get("ports"), -1), _safe_int(r.get("kills"), -1),
        )
        if got7 != exp[:7]:
            return False
        u_pair = (_safe_int(r.get("units"), -1), _safe_int(r.get("strength"), -1))
        if saved["ver"] >= 26 and u_pair != exp[7:9]:
            return False
        if saved["ver"] < 26 and u_pair not in (exp[7:9], exp[9:11]):
            return False
    return True


def _max_tsv_col(fp: Path, col: str) -> int:
    try:
        return max((_safe_int(row.get(col), 0) for row in records(fp)), default=0)
    except (OSError, ValueError, csv.Error):
        return 0


def _has_real_save_file(folder: Path) -> bool:
    for nm in ("initial.ew4save", "final.ew4save"):
        fp = folder / nm
        if fp.is_file():
            try:
                with fp.open("rb") as fh:
                    hd = fh.read(8)
                if not hd or hd == b"EW4CPPS\x00" or (len(hd) < 8 and b"EW4CPPS\x00".startswith(hd)):
                    return True
            except OSError:
                return True
    return False


def _file_ends_with_newline(fp: Path) -> bool:
    if not fp.is_file():
        return False
    try:
        sz = fp.stat().st_size
        if sz <= 0:
            return False
        with fp.open("rb") as fh:
            fh.seek(sz - 1)
            return fh.read(1) in (b"\n", b"\r")
    except OSError:
        return False


def _has_complete_initial_country_snapshot(folder: Path, round_rows: Sequence[Dict[str, str]], seat: int, fid_em: Dict[str, Any]) -> bool:
    if not round_rows:
        return False
    r0_seat, obs_rounds = int(round_rows[0]["seat"]), {int(r["round"]) for r in round_rows}
    if len(obs_rounds) > 1 or sum(1 for r in round_rows if int(r["seat"]) == r0_seat) > 1:
        return True
    if not _file_ends_with_newline(folder / "rounds.tsv"):
        return False
    obs_seats, init_p = {int(r["seat"]) for r in round_rows}, folder / "initial.ew4save"
    init_sv, final_sv = _decode_ew4save_summary(init_p), _decode_ew4save_summary(folder / "final.ew4save")
    exp_seats = {int(k) for sv in (init_sv, final_sv) if sv is not None for k in sv["countries"]}
    roster_ok = (init_sv is not None) or (final_sv is not None) or (obs_seats == set(range(32)))
    for fn, cols in (("country-turns.tsv", ("country",)), ("theater-metrics.tsv", ("seat",)), ("commands.tsv", ("seat",)), ("cities.tsv", ("previous_seat", "new_seat")), ("merit-ledger.tsv", ("country",)), ("unit-lineage.tsv", ("country",))):
        if (folder / fn).is_file():
            f_rows = list(records(folder / fn))
            exp_seats.update(s for r in f_rows for c in cols if (s := _safe_int(r.get(c), -1)) >= 0)
            if fn in ("country-turns.tsv", "theater-metrics.tsv") and len({_safe_int(r.get("round"), 0) for r in f_rows if _safe_int(r.get("round"), 0) > 0}) > 1:
                roster_ok = True
    exp_seats.update(int(fid_em[fk]) for fk in ("exp_seat", "ledger_seat") if fid_em.get(fk) is not None and int(fid_em[fk]) >= 0)
    return bool(roster_ok and exp_seats.issubset(obs_seats))


def _has_complete_terminal_country_snapshot(
    folder: Path,
    round_rows: Optional[Sequence[Dict[str, str]]] = None,
    *,
    played_rounds: Optional[Sequence[int]] = None,
    max_cmd_round: Optional[int] = None,
    city_events: Optional[Sequence[Dict[str, str]]] = None,
) -> bool:
    rounds_p = folder / "rounds.tsv"
    if not _file_ends_with_newline(rounds_p):
        return False
    r_list = list(round_rows) if round_rows is not None else list(records(rounds_p))
    if not r_list:
        return False
    seat_counts: Counter[int] = Counter()
    last_round_by_seat: Dict[int, int] = {}
    last_defeated_by_seat: Dict[int, int] = {}
    last_rows_by_seat: Dict[int, Dict[str, str]] = {}
    first_seat: Optional[int] = None
    first_seat_rounds: List[int] = []
    for row in r_list:
        s_id = int(row["seat"])
        rnd = int(row["round"])
        if first_seat is None:
            first_seat = s_id
        if s_id == first_seat:
            first_seat_rounds.append(rnd)
        seat_counts[s_id] += 1
        last_round_by_seat[s_id] = rnd
        last_defeated_by_seat[s_id] = _safe_int(row.get("defeated"), 0)
        last_rows_by_seat[s_id] = row

    if len(set(seat_counts.values())) != 1:
        return False
    n_snaps = next(iter(seat_counts.values()))
    if n_snaps < 2:
        return False
    final_snap_round = max(last_round_by_seat.values())
    if any(rv != final_snap_round for rv in last_round_by_seat.values()):
        return False
    cnt_at_final = sum(1 for rv in first_seat_rounds if rv == final_snap_round)

    timing_p = folder / "timing.tsv"
    if timing_p.is_file():
        t_rnds = list(played_rounds) if played_rounds is not None else [int(r["round"]) for r in records(timing_p)]
        if t_rnds and (n_snaps < len(t_rnds) + 1 or final_snap_round < max(t_rnds)):
            return False

    commands_p = folder / "commands.tsv"
    if commands_p.is_file():
        if max_cmd_round is None:
            max_cmd_round = max((int(r["round"]) for r in records(commands_p)), default=0)
        if max_cmd_round > 0 and not (
            final_snap_round > max_cmd_round or (final_snap_round == max_cmd_round and cnt_at_final >= 2)
        ):
            return False

    tm_p = folder / "theater-metrics.tsv"
    has_hegemony_win = False
    if tm_p.is_file():
        tm_counts: Counter[int] = Counter()
        max_tm_r = 0
        for tr in records(tm_p):
            ts = int(tr["seat"])
            tr_r = int(tr["round"])
            tm_counts[ts] += 1
            if tr_r > max_tm_r:
                max_tm_r = tr_r
            if (
                tr_r == final_snap_round
                and _safe_int(tr.get("hegemony_total"), 0) > 0
                and _safe_int(tr.get("hegemony_controlled"), 0) >= _safe_int(tr.get("hegemony_total"), 0)
                and _safe_int(tr.get("hegemony_hold"), 0) >= 2
            ):
                has_hegemony_win = True
        if tm_counts and (n_snaps < max(tm_counts.values()) or final_snap_round < max_tm_r):
            return False

    cities_p = folder / "cities.tsv"
    c_list: Sequence[Dict[str, str]] = ()
    if cities_p.is_file():
        c_list = city_events if city_events is not None else list(records(cities_p))
        max_ci_r = max((int(r["round"]) for r in c_list), default=0)
        if max_ci_r > 0 and final_snap_round < max_ci_r:
            return False
        if cnt_at_final < 2 and any(
            int(r["round"]) == final_snap_round and _safe_int(r.get("step"), 0) > 0 for r in c_list
        ):
            return False

    ct_p = folder / "country-turns.tsv"
    ct_list: List[Dict[str, str]] = []
    max_ct_next = 0
    if ct_p.is_file():
        from .observatory_and_synth import _focal_interval_status
        ct_list = list(records(ct_p))
        # Older timing-only ledgers can split a country's duration into adjacent intervals.
        split_turns = bool(ct_list) and "focal_seat" not in ct_list[0]
        _, corrupt = _focal_interval_status(ct_p, first_seat, None, set(), None, ct_list, allow_split=split_turns)
        if corrupt:
            return False
        max_ct_r = int(ct_list[-1]["round"]) if ct_list else 0
        max_ct_next = int(ct_list[-1]["next_step"]) if ct_list else 0
        if max_ct_r > 0 and not (
            final_snap_round > max_ct_r or (final_snap_round == max_ct_r and cnt_at_final >= 2)
        ):
            return False

    has_bound_steps = False
    steps_p = folder / "steps.txt"
    unclosed_steps = steps_p.is_file() and not _file_ends_with_newline(steps_p)
    if steps_p.is_file() and not unclosed_steps:
        try:
            rec_steps = int(steps_p.read_text(encoding="utf-8-sig").strip())
        except (OSError, ValueError):
            return False
        if rec_steps < 0:
            return False
        if commands_p.is_file() and rec_steps < _max_tsv_col(commands_p, "step"):
            return False
        if cities_p.is_file():
            max_ci_step = max((_safe_int(r.get("step"), 0) for r in c_list), default=0)
            if rec_steps < max_ci_step:
                return False
        if max_ct_next > rec_steps:
            return False
        has_bound_steps = rec_steps == 0 or (bool(ct_list) and max_ct_next == rec_steps and _file_ends_with_newline(ct_p))

    has_bound_final_save = False
    matched_checkpoint = False
    final_save_p = folder / "final.ew4save"
    if final_save_p.is_file():
        try:
            with final_save_p.open("rb") as fs_fh:
                fs_head = fs_fh.read(8)
            fs_size = final_save_p.stat().st_size
        except OSError:
            return False
        if fs_size <= 0:
            return False
        if fs_head == b"EW4CPPS\x00" or (0 < len(fs_head) < 8 and b"EW4CPPS\x00".startswith(fs_head)):
            saved = _decode_ew4save_summary(final_save_p)
            if saved is None or not _snapshot_matches_save(last_rows_by_seat, final_snap_round, saved):
                return False
            matched_checkpoint = True
        has_bound_final_save = True

    has_obs_limit_reached = False
    exp_p = folder / "experiment.tsv"
    if exp_p.is_file():
        exp_r = list(records(exp_p))
        if exp_r and str(exp_r[0].get("observation_rounds", "")).strip():
            obs_lim = _safe_int(exp_r[0].get("observation_rounds"), 0)
            has_obs_limit_reached = (obs_lim > 0 and final_snap_round >= obs_lim + 1
                                     and n_snaps >= obs_lim - first_seat_rounds[0] + 2)
    if unclosed_steps:
        # Marked native snapshots can exhaust the declared observation limit on their own.
        # Older resumed segments and opaque saves still need their own duration.
        marked = "focal_seat" in r_list[0]
        return (matched_checkpoint and (first_seat_rounds[0] == 1 or marked)) or (marked and has_obs_limit_reached)
    has_game_over = (
        cnt_at_final >= 2
        or sum(1 for dv in last_defeated_by_seat.values() if dv == 0) <= 1
        or has_hegemony_win
    )
    return bool(has_bound_final_save or has_bound_steps or has_obs_limit_reached or has_game_over)


def _verified_endgame_player_won(folder: Path, final_snap_round: Optional[int], win_transfers: Optional[int], *, _snap_verified: bool = False) -> Optional[bool]:
    if not _snap_verified and (folder / "rounds.tsv").is_file() and not _has_complete_terminal_country_snapshot(folder):
        return None
    fin_sv = _decode_ew4save_summary(folder / "final.ew4save")
    if fin_sv is not None:
        return fin_sv["player_won"] if (final_snap_round is None or fin_sv["round"] == final_snap_round) else None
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
                except (OSError, ValueError):
                    ok = False
            elif (folder / "country-turns.tsv").is_file() and "observed_steps" in eg:
                ct_max = _max_tsv_col(folder / "country-turns.tsv", "next_step")
                if ct_max > 0 and eg["observed_steps"] != ct_max:
                    ok = False
            fin_sv = _decode_ew4save_summary(folder / "final.ew4save")
            if fin_sv is not None and (fin_sv["player_won"] != bool(eg["player_won"]) or ("final_snapshot_round" in eg and eg["final_snapshot_round"] != fin_sv["round"])):
                ok = False
            if ok:
                return bool(eg["player_won"])
    if all((folder / fn).is_file() for fn in ("final.ew4save", "steps.txt", "timing.tsv", "rounds.tsv", "cities.tsv", "commands.tsv")):
        try:
            rep = endgame_report(folder)
        except (OSError, ValueError):
            return None
        if rep.get("player_won") is not None:
            return bool(rep["player_won"])
    return None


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
                "seat": s_id, "seed": seed, "score": score, "initial_cities": init_c, "final_cities": fin_c,
                "initial_strength": init_str, "final_strength": fin_str, "player_won": won,
                "survived": not defeated and (fin_c > 0 or fin_str > 0), "power_curve": power_curve,
                "power_by_round": power_by_round, "has_round_identity": has_round_identity,
                "_exp_seed": folder_id.get("exp_seed"), "_exp_seat": folder_id.get("exp_seat"),
                "_r1doc_sig": folder_id.get("r1doc_sig"), "_initial_save_sha256": folder_id.get("initial_save_sha256"),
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
        score = 100.0 * (fin_c - init_c) + 0.15 * (fin_str - init_str) + 0.05 * (fin_gold + fin_ind) + outcome_bonus
        out_rec2 = {
            "seat": s_id, "seed": seed, "score": score, "initial_cities": init_c, "final_cities": fin_c,
            "initial_strength": init_str, "final_strength": fin_str, "player_won": won,
            "survived": not defeated and (fin_c > 0 or fin_str > 0), "power_curve": power_curve,
            "power_by_round": power_by_round, "has_round_identity": has_round_identity,
            "_exp_seed": folder_id.get("exp_seed"), "_exp_seat": folder_id.get("exp_seat"),
            "_r1doc_sig": folder_id.get("r1doc_sig"), "_initial_save_sha256": folder_id.get("initial_save_sha256"),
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
            "seat": s_id, "seed": seed, "folder": str(folder), "score": 0.0,
            "initial_cities": 0, "final_cities": 0, "initial_strength": 0, "final_strength": 0,
            "player_won": None, "survived": False, "rounds": [], "power_curve": [],
            "power_by_round": None, "has_round_identity": False, "_missing_rounds_tsv": True,
            "_exp_seed": exp_seed, "_exp_seat": exp_seat, "_r1doc_sig": folder_id.get("r1doc_sig"),
            "_initial_save_sha256": folder_id.get("initial_save_sha256"), "_identity_mismatch": raw_id_mismatch,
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
    score = 100.0 * (fin_c - init_c) + 0.15 * (fin_str - init_str) + 0.05 * (fin_gold + fin_ind) + outcome_bonus
    power_by_round = {int(r["round"]): _power_index(int(r["cities"]), int(r["strength"])) for r in seat_rows}
    ordered_rounds = sorted(power_by_round.keys())
    power_curve = [power_by_round[r] for r in ordered_rounds]
    return {
        "seat": s_id, "seed": seed, "folder": str(folder), "score": score,
        "initial_cities": init_c, "final_cities": fin_c, "initial_strength": init_str, "final_strength": fin_str,
        "player_won": won, "survived": not defeated, "rounds": ordered_rounds, "power_curve": power_curve,
        "power_by_round": power_by_round, "has_round_identity": True, "_exp_seed": exp_seed, "_exp_seat": exp_seat,
        "_r1doc_sig": folder_id.get("r1doc_sig"), "_initial_save_sha256": folder_id.get("initial_save_sha256"),
        "_identity_mismatch": raw_id_mismatch,
    }
