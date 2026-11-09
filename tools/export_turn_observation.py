"""Export original turn inputs/results without calculating expected game rules."""
import argparse
import hashlib
import json
from pathlib import Path


def require(condition, message):
    if not condition:
        raise ValueError(message)


def country_fields(country):
    if country is None:
        return ["NONE"]
    name = country["name"]
    require(name.isascii() and name.isalpha(), "Invalid country identity")
    return [name, country["group"], country["flags"][0], country["words"][11]]


def unit_fields(unit):
    if unit is None:
        return [0]
    definition, words, flags = unit["definition"], unit["words"], unit["flags"]
    require(len(definition) == 12 and len(words) == 21 and len(flags) == 5, "Incomplete unit capture")
    values = [1, *country_fields(unit["country"]), *definition[:5], *definition[6:]]
    values.extend(words[index] for index in (0, 1, 2, 5, 6, 7, 8, 9, 10, 11, 16, 17, 18, 19))
    require(all(value in (0, 1) for value in flags[1:4]), "Unsupported unit flag value")
    values.extend(flags[1:4])
    general = unit["general"]
    values.append(int(general is not None))
    if general is not None:
        state = general["words"]
        require(len(state) == 16 and len(general["skills"]) == 4, "Incomplete general capture")
        values.extend([general["id"], state[0], state[1], *state[4:11], state[12], *state[13:15], *general["skills"]])
    return values


def tile_fields(tile):
    if tile is None:
        return [-1]
    values = [tile["id"], *tile["coordinates"][:2], tile["active"], tile["world"][0], tile["vegetation"], tile["fire"]]
    construction = tile["construction"]
    values.extend([-1, 0] if construction is None else construction[:2])
    values.extend([tile["constructionSupply"], *country_fields(tile["country"]), *unit_fields(tile["unit"])])
    return values


def unchanged_unit_identity(before, after):
    require((before is None) == (after is None), "Turn changed unit existence")
    if before is not None:
        for field in ("pointer", "definition", "general", "country"):
            require(before[field] == after[field], f"Turn changed unit {field}")


def export(source):
    records = [json.loads(line)["message"] for line in source.read_text(encoding="utf-8").splitlines()]
    require(records and records[0].get("kind") == "provenance", "Missing provenance")
    require(records[0]["baseSha256"] == "d8e57c5723dc008cdc94ab63e70630edf5b61566b9c4fd8727ba2e85f5e94288", "Wrong original APK")
    require(not any(record.get("type") == "error" for record in records), "Probe reported an error")
    events = [record["payload"] for record in records if "sequence" in record.get("payload", {})]
    require(events and events[0]["kind"] == "start" and events[-1]["kind"] == "stop", "Incomplete recording")
    require([event["sequence"] for event in events] == list(range(len(events))), "Missing/reordered event")
    require(sum(event["kind"] == "start" for event in events) == 1, "Expected one recording interval")
    rows = {"END_TILE": [], "RESET": [], "HEAL": []}
    stack = []
    rng = events[0]["rng"]
    for event in events:
        kind = event["kind"]
        if kind == "rng":
            require(event["before"] == rng, "Missing RNG observation")
            rng = event["after"]
        if "rng" in event:
            require(event["rng"] == rng, "Unobserved RNG state change")
        if kind not in ("effect-enter", "effect-leave", "battle-enter", "battle-leave"):
            continue
        if kind.endswith("enter"):
            require(event["callId"] == event["sequence"], "Invalid call identity")
            stack.append(event)
            continue
        require(stack and stack[-1]["callId"] == event["callId"], "Unclosed or misnested call")
        entry = stack.pop()
        require(entry.get("effect") == event.get("effect") and entry["kind"].split("-")[0] == kind.split("-")[0], "Call/return mismatch")
        effect = entry.get("effect")
        if effect not in ("tile-turn-end", "unit-turn-reset", "unit-recovery"):
            continue
        before, after = entry["state"], event["state"]
        require(entry["round"] == event["round"], "Round changed inside unit/tile operation")
        values = [entry["callId"], entry["round"], int(entry["rng"], 16), int(event["rng"], 16)]
        if effect == "tile-turn-end":
            for field in ("id", "coordinates", "active", "world", "vegetation", "installation", "country"):
                require(before[field] == after[field], f"Tile turn changed {field}")
            unchanged_unit_identity(before["unit"], after["unit"])
            neighbors = entry["neighbors"]
            require(neighbors is not None and len(neighbors) == 6, "Missing neighborhood")
            values.extend(tile_fields(before))
            for neighbor in neighbors:
                values.extend(tile_fields(neighbor))
            values.extend(tile_fields(after))
            rows["END_TILE"].append(values)
        else:
            unchanged_unit_identity(before, after)
            if effect == "unit-recovery":
                values.append(entry["argument"])
            values.extend(unit_fields(before))
            values.extend(unit_fields(after))
            rows["RESET" if effect == "unit-turn-reset" else "HEAL"].append(values)
    require(not stack, "Incomplete natural calls")
    require(all(rows.values()), "Missing turn/reset/recovery evidence")
    lines = ["EW4-TURN-NATURAL 1", "TRACE " + hashlib.sha256(source.read_bytes()).hexdigest()]
    for section, values in rows.items():
        lines.append(f"{section} {len(values)}")
        lines.extend(" ".join(map(str, row)) for row in values)
    lines.append("END")
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    result = export(args.source)
    with args.output.open("x", encoding="utf-8", newline="\n") as stream:
        stream.write(result)
    print("Exported complete natural turn calls with RNG continuity")


if __name__ == "__main__":
    main()
