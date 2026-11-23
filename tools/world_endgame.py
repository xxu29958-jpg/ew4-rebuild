"""Read the final played rounds of a completed EW4 observation or continuation."""
import argparse
from collections import Counter
import csv
import json
from pathlib import Path
import statistics


def records(path):
    with path.open(encoding="utf-8", newline="") as stream:
        yield from csv.DictReader(stream, delimiter="\t")


def endgame_report(folder, window=50):
    if window <= 0:
        raise ValueError("The observation window must be positive")
    if not (folder / "final.ew4save").is_file():
        raise ValueError(f"Missing final game save in {folder}")
    steps = int((folder / "steps.txt").read_text(encoding="utf-8").strip())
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


def _percentile(values, pct):
    if not values:
        return 0
    ordered = sorted(values)
    idx = (len(ordered) * pct + 99) // 100 - 1
    return ordered[max(0, min(len(ordered) - 1, idx))]


def experience_metrics(folder, seat=None):
    exp_rows = list(records(folder / "experiment.tsv")) if (folder / "experiment.tsv").is_file() else []
    scenario = exp_rows[0]["scenario"] if exp_rows else "world1805-v3.btl"
    if seat is None:
        if not exp_rows:
            raise ValueError(f"Missing seat argument and experiment.tsv in {folder}")
        seat = int(exp_rows[0]["seat"])

    endgame_path = folder / "endgame.json"
    report = json.loads(endgame_path.read_text(encoding="utf8")) if endgame_path.is_file() else endgame_report(folder)

    round_rows = [r for r in records(folder / "rounds.tsv")]
    seat_rows = [r for r in round_rows if int(r["seat"]) == seat]
    if not seat_rows:
        raise ValueError(f"No round snapshots for seat {seat} in {folder}")

    timing_rows = list(records(folder / "timing.tsv"))
    played_rounds = [int(r["round"]) for r in timing_rows]

    attack_kinds = {"3", "10", "attack", "steady_attack"}
    move_kinds = {"1", "move"}
    active_by_round = Counter()
    seat_attack_rounds = set()
    global_attack_rounds = set()
    for row in records(folder / "commands.tsv"):
        rnd = int(row["round"])
        kind = row["kind"]
        cmd_seat = int(row["seat"])
        if kind in attack_kinds:
            global_attack_rounds.add(rnd)
            if cmd_seat == seat:
                seat_attack_rounds.add(rnd)
        if cmd_seat == seat:
            if kind in move_kinds and row["source"] == row["target"]:
                continue
            active_by_round[rnd] += 1

    city_events = list(records(folder / "cities.tsv"))
    global_city_rounds = [int(r["round"]) for r in city_events]
    vienna_tile = 6811 if "theater" in scenario else 6809
    vienna_losses = [
        int(r["round"])
        for r in city_events
        if int(r["tile"]) == vienna_tile and int(r["previous_seat"]) == 2
    ]

    exchanges = {}
    for row in round_rows:
        rnd = int(row["round"])
        exchanges[rnd] = exchanges.get(rnd, 0) + int(row["city_losses"])
    longest = streak = 0
    for rnd in sorted(exchanges)[1:]:
        streak = 0 if exchanges[rnd] else streak + 1
        longest = max(longest, streak)

    seat_contact_rounds = set(seat_attack_rounds)
    for row in seat_rows:
        rnd = int(row["round"])
        if int(row["city_gains"]) > 0 or int(row["city_losses"]) > 0 or int(row["kills"]) > 0:
            seat_contact_rounds.add(rnd)

    global_contact_candidates = set(global_attack_rounds) | set(global_city_rounds)

    # §11.4: active defend (1) or regroup (2) preparation does NOT count as meaningless waiting.
    idle_non_prep = 0
    seat_by_round = {int(r["round"]): r for r in seat_rows}
    for rnd in played_rounds:
        snap = seat_by_round.get(rnd)
        if not snap or int(snap.get("defeated", 0)) != 0:
            continue
        if int(snap["units"]) == 0 and int(snap["cities"]) == 0:
            continue
        if active_by_round.get(rnd, 0) == 0 and int(snap["mission"]) not in (1, 2):
            idle_non_prep += 1

    theater_path = folder / "theater-metrics.tsv"
    opening_doctrine = ""
    directive_rounds = reserve_assignment_rounds = support_grant_rounds = honors_count = dip_events = 0
    if theater_path.is_file():
        t_rows = [r for r in records(theater_path) if int(r["seat"]) == seat]
        if t_rows:
            opening_doctrine = t_rows[0]["doctrine"]
            played_set = set(played_rounds)
            played_t = [r for r in t_rows if int(r["round"]) in played_set]
            directive_rounds = sum(1 for r in played_t if int(r["directive_count"]) > 0)
            reserve_assignment_rounds = sum(1 for r in played_t if int(r["assigned_reserves"]) > 0)
            support_grant_rounds = sum(
                1 for r in played_t if int(r["support_money"]) > 0 or int(r["support_industry"]) > 0
            )
            honors_count = max(int(r["honors_count"]) for r in t_rows)
            dip_events = max(int(r["diplomatic_events"]) for r in t_rows)

    plan_p95 = [int(r["planning_p95_us"]) for r in timing_rows]
    settle_p95 = [int(r["settle_p95_us"]) for r in timing_rows]
    elapsed_ms = [int(r["elapsed_ms"]) for r in timing_rows]
    final = seat_rows[-1]

    return {
        "scenario": scenario,
        "seat": seat,
        "played_rounds": len(played_rounds),
        "first_effective_contact_round": min(global_contact_candidates) if global_contact_candidates else None,
        "first_seat_contact_round": min(seat_contact_rounds) if seat_contact_rounds else None,
        "idle_non_prep_rounds": idle_non_prep,
        "opening_doctrine": opening_doctrine or None,
        "directive_rounds": directive_rounds,
        "reserve_assignment_rounds": reserve_assignment_rounds,
        "support_grant_rounds": support_grant_rounds,
        "honors_count": honors_count,
        "diplomatic_event_count": dip_events,
        "initial_cities": int(seat_rows[0]["cities"]),
        "final_cities": int(final["cities"]),
        "seat_city_gains": sum(int(r["city_gains"]) for r in seat_rows),
        "seat_city_losses": sum(int(r["city_losses"]) for r in seat_rows),
        "seat_units_created": sum(int(r["units_created"]) for r in seat_rows),
        "seat_units_removed": sum(int(r["units_removed"]) for r in seat_rows),
        "final_gold": int(final["gold"]),
        "final_industry": int(final["industry"]),
        "final_food": int(final["food"]),
        "vienna_first_loss_round": min(vienna_losses) if vienna_losses else None,
        "city_transfers_window": report["city_transfers"],
        "longest_rounds_without_city_loss": longest,
        "cityless_countries_count": len(report["countries_with_troops_but_no_cities"]),
        "planning_p95_us_median": int(statistics.median(plan_p95)) if plan_p95 else 0,
        "planning_p95_us_max": max(plan_p95) if plan_p95 else 0,
        "settle_p95_us_median": int(statistics.median(settle_p95)) if settle_p95 else 0,
        "round_elapsed_ms_median": int(statistics.median(elapsed_ms)) if elapsed_ms else 0,
        "round_elapsed_ms_p95": _percentile(elapsed_ms, 95),
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("observation", type=Path)
    parser.add_argument("--window", default=50, type=int)
    parser.add_argument("--metrics", action="store_true")
    args = parser.parse_args()
    data = experience_metrics(args.observation) if args.metrics else endgame_report(args.observation, args.window)
    print(json.dumps(data, indent=2))
