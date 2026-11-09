"""Export original morale results, separating natural map data from synthetic calls."""
import argparse
import hashlib
import json
from pathlib import Path


def require(condition, message):
    if not condition:
        raise ValueError(message)


def export(source):
    records = [json.loads(line)["message"] for line in source.read_text(encoding="utf-8").splitlines()]
    require(records and records[0].get("kind") == "provenance", "Missing provenance")
    require(records[0]["baseSha256"] == "d8e57c5723dc008cdc94ab63e70630edf5b61566b9c4fd8727ba2e85f5e94288", "Wrong original APK")
    require(not any(record.get("type") == "error" for record in records), "Probe reported an error")
    queries = [record["payload"] for record in records if record.get("payload", {}).get("kind") == "morale-query"]
    require(len(queries) == 1, "Expected exactly one morale query")
    query = queries[0]
    require(query["version"] == 1 and query["rngBefore"] == query["rngAfter"], "Wrong version or changed RNG")
    require(any(record.get("payload", {}).get("kind") == "natural-map" for record in records), "No natural map selection")
    lines = ["EW4-MORALE 1", "TRACE " + hashlib.sha256(source.read_bytes()).hexdigest()]
    require(len(query["profiles"]) == 8, "Incomplete skill profiles")
    lines.append("PROFILES 8")
    for index, profile in enumerate(query["profiles"]):
        values = [-1, -1, -1, -1, -1] if profile is None else [profile["active"], *profile["skills"]]
        require(len(values) == 5, "Wrong profile shape")
        lines.append(" ".join(map(str, [index, *values])))
    for name, key, count, width in [("RECALCULATE", "recalculations", 7680, 9),
                                   ("OPERATIONS", "operations", 880, 8),
                                   ("NEIGHBORS", "neighborhoods", 17668, 11),
                                   ("UPDATES", "updates", 9, 12)]:
        rows = query[key]
        require(len(rows) == count and all(len(row) == width for row in rows), f"Incomplete {name} coverage")
        if name == "NEIGHBORS":
            unique = {}
            for row in rows:
                key = tuple(row[:-2])
                require(key not in unique or unique[key] == row, "Repeated neighbor input has different results")
                unique[key] = row
            # The mask=63 boundary sweep repeats four ordinary configurations
            # at each of four centers. Count them once in the replay fixture.
            require(len(unique) == count - 16, "Unexpected repeated neighbor input coverage")
            rows = list(unique.values())
            count = len(rows)
        if name == "UPDATES":
            keys = [tuple(row[:7]) for row in rows]
        elif name == "NEIGHBORS":
            keys = [tuple(row[:-2]) for row in rows]
        else:
            keys = [tuple(row[:-4]) for row in rows]
        require(len(set(keys)) == len(keys), f"Duplicate {name} input")
        lines.append(f"{name} {count}")
        lines.extend(" ".join(map(str, row)) for row in rows)
    units = query["liveUnits"]
    require(units and len({unit["id"] for unit in units}) == len(units), "Empty/duplicate natural units")
    lines.append(f"LIVE {len(units)}")
    for unit in units:
        row = [unit["id"], *unit["state"], unit["strength"], unit["group"], unit["pressure"],
               int(unit["opposed"]), int(unit["surrounded"])]
        require(len(row) == 10, "Wrong natural state shape")
        lines.append(" ".join(map(str, row)))
    lines.append("END")
    return "\n".join(lines) + "\n"


def export_turns(source):
    records = [json.loads(line)["message"] for line in source.read_text(encoding="utf-8").splitlines()]
    require(records and records[0].get("kind") == "provenance", "Missing turn provenance")
    require(records[0]["baseSha256"] == "d8e57c5723dc008cdc94ab63e70630edf5b61566b9c4fd8727ba2e85f5e94288", "Wrong original APK")
    require(not any(record.get("type") == "error" for record in records), "Probe reported an error")
    events = [record["payload"] for record in records if "sequence" in record.get("payload", {})]
    require(events and events[0]["kind"] == "start" and events[-1]["kind"] == "stop", "Incomplete recording")
    require([event["sequence"] for event in events] == list(range(len(events))), "Missing/reordered event")
    pending = {}
    rows = []
    turns = 0
    nested_recalculations = {}
    for event in events:
        kind = event["kind"]
        if kind not in ("effect-enter", "effect-leave"):
            continue
        call = event["callId"]
        if kind == "effect-enter":
            require(call not in pending, "Repeated open call")
            if event["effect"] == "unit-turn-reset":
                nested_recalculations[call] = 0
            elif event["effect"] == "morale-recalculation":
                for parent_call, parent in pending.items():
                    if parent["effect"] == "unit-turn-reset" and parent["state"]["pointer"] == event["state"]["pointer"]:
                        nested_recalculations[parent_call] += 1
            pending[call] = event
            continue
        require(call in pending, "Return without entry")
        entry = pending.pop(call)
        effect = entry["effect"]
        require(effect == event["effect"], "Call/return effect mismatch")
        if effect not in ("unit-turn-reset", "morale-recalculation"):
            continue
        before, after = entry["state"], event["state"]
        require(before["pointer"] == after["pointer"], "Unit identity changed")
        require(entry["rng"] == event["rng"], "Morale call changed RNG")
        require(before["general"] == after["general"], "Commander changed during morale update")
        require(before["country"] == after["country"], "Country changed during morale update")
        general = before["general"]
        profile = [-1, -1, -1, -1, -1] if general is None else [general["words"][12], *general["skills"]]
        require(len(profile) == 5 and -1 <= profile[0] <= 4, "Unsupported active skill profile")
        operation = "recalculate"
        if effect == "unit-turn-reset":
            require(nested_recalculations.pop(call) == 1, "Turn lacks exactly one nested morale calculation")
            operation = "turn"
            turns += 1
        row = [operation, *profile, before["country"]["words"][11],
               *before["words"][7:11], *after["words"][7:11]]
        require(len(row) == 15, "Wrong turn state shape")
        rows.append(" ".join(map(str, row)))
    require(not pending and not nested_recalculations and turns > 0, "Incomplete natural calls")
    lines = ["EW4-MORALE-TURNS 1", "TRACE " + hashlib.sha256(source.read_bytes()).hexdigest(),
             f"CALLS {len(rows)}", *rows, "END"]
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--turns", action="store_true", help="Export natural unit-turn morale observations")
    args = parser.parse_args()
    result = export_turns(args.source) if args.turns else export(args.source)
    with args.output.open("x", encoding="utf-8", newline="\n") as stream:
        stream.write(result)
    print("Exported separate synthetic and natural original morale observations")


if __name__ == "__main__":
    main()
