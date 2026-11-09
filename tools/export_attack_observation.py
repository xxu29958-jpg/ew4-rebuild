"""Export original target observations; never derive expectations from C++ or saves."""

import argparse
import json
from pathlib import Path


def export(source, destination):
    messages = [json.loads(line)["message"] for line in source.read_text(encoding="utf-8").splitlines()]
    if any(message.get("type") == "error" for message in messages):
        raise ValueError("Probe reported an error")
    payloads = [message.get("payload", {}) for message in messages]
    snapshots = [payload for payload in payloads if payload.get("kind") == "attack-target-query"]
    selections = [payload for payload in payloads if payload.get("kind") == "observed-selection"]
    if len(snapshots) != 1 or not selections:
        raise ValueError("Require one snapshot following a natural selection")
    snapshot = snapshots[0]
    if snapshot["map"] != selections[-1]["map"] or snapshot["rngBefore"] != snapshot["rngAfter"]:
        raise ValueError("Map provenance or RNG invariance failed")
    units = snapshot["units"]
    ids = [unit["id"] for unit in units]
    if not ids or ids != sorted(set(ids)) or ids != [query["source"] for query in snapshot["queries"]]:
        raise ValueError("Incomplete or duplicate source coverage")
    selected = next(query for query in snapshot["queries"] if query["source"] == selections[-1]["source"])
    if selected["targets"] != selections[-1]["targets"]:
        raise ValueError("Natural cache differs from queried targets")
    lines = ["EW4-ATTACK-OBSERVATION 1", f"GRID {snapshot['width']} {snapshot['height']}", f"UNITS {len(units)}"]
    for unit, query in zip(units, snapshot["queries"]):
        name = unit["countryName"]
        if not name.isascii() or not name.isalpha() or unit["attackFlag"] not in (0, 1) or unit["canAct"] not in (0, 1):
            raise ValueError("Invalid observed country or boolean")
        values = [unit[key] for key in ("id", "countryName", "group", "strength", "movement", "morale", "cooldown", "attackFlag", "minimumRange", "maximumRange", "canAct")]
        lines.append(" ".join(map(str, values)))
        targets = query["targets"]
        if targets != sorted(set(targets)) or any(target not in ids for target in targets):
            raise ValueError("Invalid target vector")
        lines.append(" ".join(map(str, ["TARGETS", len(targets), *targets])))
        pairs = query["rangeChecks"]
        if [pair[0] for pair in pairs] != ids or any(pair[1] not in (0, 1) for pair in pairs):
            raise ValueError("Incomplete range comparison coverage")
        lines.append(" ".join(map(str, ["RANGES", len(pairs), *[value for pair in pairs for value in pair]])))
    lines.append("END")
    with destination.open("x", encoding="utf-8", newline="\n") as stream:
        stream.write("\n".join(lines) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    export(args.source, args.destination)
