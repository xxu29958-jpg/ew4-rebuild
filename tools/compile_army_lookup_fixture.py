"""Adapt original read-only army lookups to private C++ validation input."""

import argparse
import json
from pathlib import Path


def compile_fixture(capture, output):
    events = [json.loads(line).get("message", {}).get("payload", {})
              for line in capture.read_text(encoding="utf-8").splitlines()]
    queries = [event for event in events if event.get("kind") == "army-catalog-query"]
    snapshots = [event for event in events if event.get("kind") == "query-snapshot"]
    if len(queries) != 1 or len(snapshots) != 1:
        raise ValueError("Expected exactly one completed catalog query and snapshot")
    if snapshots[0]["rngBefore"] != snapshots[0]["rngAfter"]:
        raise ValueError("Original catalog query advanced RNG")
    rows = queries[0]["catalog"]
    lines = ["EW4-ARMY-LOOKUPS 2", str(len(rows))]
    seen = set()
    for row in rows:
        key = (row["country"], row["type"], row["grade"])
        if key in seen:
            raise ValueError("Duplicate original army lookup")
        seen.add(key)
        definition = row["definition"]
        values = [*key, int(definition is not None)]
        if definition is not None:
            if len(definition) != 12:
                raise ValueError("Unexpected original army definition layout")
            # Offset +0x1c (word 5) has no classified XML writer. Do not turn
            # its observed zero into an invented content field.
            values.extend(value for index, value in enumerate(definition) if index != 5)
        lines.append(" ".join(str(value) for value in values))
    terrains = queries[0]["terrainMapping"]
    if len({row[0] for row in terrains}) != len(terrains):
        raise ValueError("Duplicate observed terrain mapping")
    lines.append(f"TERRAIN_IDS {len(terrains)}")
    lines.extend(f"{terrain_id} {terrain_type}" for terrain_id, terrain_type in terrains)
    lines.append("END")
    with output.open("x", encoding="utf-8", newline="\n") as stream:
        stream.write("\n".join(lines) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    compile_fixture(args.capture, args.output)
