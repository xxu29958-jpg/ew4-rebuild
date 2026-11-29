"""Read the bounded Stage 0b and G/U diagnostic ledgers of one host run."""
import csv
from collections import Counter
from pathlib import Path


def operator_smoke(folder: Path, seat: int | None) -> dict:
    def rows(path, required):
        with path.open(encoding="utf-8", newline="") as data:
            reader = csv.DictReader(data, delimiter="\t")
            if not set(required) <= set(reader.fieldnames or ()):
                raise ValueError(f"Missing columns in {path}")
            result = list(reader)
            if any(None in row or None in row.values() for row in result):
                raise ValueError(f"Malformed row in {path}")
            return result

    meta, = rows(folder / "experiment.tsv", ["seat", "tuning"])
    seat = int(meta["seat"]) if seat is None else seat
    trial = [s.split("=", 1)[1] for s in meta["tuning"].split(";") if s.startswith("seat-v35-operators=")]
    trial_seat, bits = trial[0].split(":") if len(trial) == 1 else ("-1", "00")
    if len(trial) > 1 or bits not in ("00", "01", "10", "11"):
        raise ValueError("Ambiguous operator mask")
    probes = folder / "probes"
    opportunities = rows(probes/"opportunities.tsv", ["step", "seat", "ordinal", "order_source", "planner_owner", "committed"])
    actions = rows(probes/"actions.tsv", ["command_id", "step", "seat", "plan_step", "ordinal", "actor_unit_id"])
    settled = rows(probes/"settlements.tsv", ["command_id", "step", "applied"])
    decisions = rows(probes/"reviews.tsv", ["step", "round", "seat", "candidate", "sector"])
    events = rows(probes/"operators.tsv", ["step", "round", "seat", "event", "value"])
    keys = [(r["step"], r["seat"], r["ordinal"]) for r in opportunities]
    if len(set(keys)) != len(keys):
        raise ValueError("Duplicate opportunity")
    ids = [(r["step"], r["command_id"]) for r in actions]
    settlements = [(r["step"], r["command_id"]) for r in settled]
    if len(set(ids)) != len(ids) or ids != settlements:
        raise ValueError("Command and settlement identities disagree")
    effective = [r for r in events if r["event"] == "effective_mask"]
    if Counter((r["step"], r["seat"]) for r in effective) != Counter((r["step"], r["seat"]) for r in opportunities):
        raise ValueError("Missing effective mask for a planning opportunity")
    if any(int(r["value"]) != (int(bits, 2) if int(r["seat"]) == int(trial_seat) else 0) for r in effective):
        raise ValueError("Declared and effective masks disagree")
    counts = Counter()
    for r in events:
        if int(r["seat"]) == seat and r["event"] != "effective_mask":
            counts[r["event"]] += int(r["value"])
    city_windows = {}
    for name, tile in (("Ulm", "6797"), ("Venice", "8314")):
        targets = [row for row in actions if row["to_tile"] == tile]
        city_windows[name] = {"tile": int(tile),
                              "reviews": sum(r["chosen_target"] == tile for r in decisions),
                              "opportunities": sum(r["target_tile"] == tile for r in opportunities),
                              "actions": len(targets), "applied": sum(
                                  s["applied"] == "1" for a, s in zip(actions, settled) if a["to_tile"] == tile),
                              "acting_seats": sorted({int(a["seat"]) for a in targets})}
    return {"city_windows": city_windows, "seat": seat, "mask": bits if int(trial_seat) == seat else "00", "reviews": len(decisions),
            "opportunities": len(keys), "actions": len(ids), "settlements": len(settled),
            "focal_opportunities": sum(int(r["seat"]) == seat for r in opportunities),
            "operator_counts": {k: counts[k] for k in ("g_field", "g_numerator", "u_considered",
                "u_no_slot", "u_forecast", "u_seed", "u_verified", "u_after_attack_open", "u_after_attack_closed")}}
