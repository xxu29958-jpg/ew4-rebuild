"""Export natural fire calls; keep original results separate from the rebuild."""
import argparse
import hashlib
import json
from pathlib import Path


def require(condition, message):
    if not condition:
        raise ValueError(message)


def unit_values(unit):
    if unit is None:
        return [0, 0, 0, 0, 0, 0, -1, -1, -1, -1, -1, -1, -1]
    general = unit["general"]
    profile = [-1] * 7 if general is None else [general["words"][12], *general["skills"], *general["words"][13:15]]
    require(len(profile) == 7 and -1 <= profile[0] <= 4, "Unsupported general profile")
    return [1, unit["definition"][1], *unit["words"][:2], unit["words"][11], unit["flags"][1], *profile]


def export(source):
    records = [json.loads(line)["message"] for line in source.read_text(encoding="utf-8").splitlines()]
    require(records and records[0].get("kind") == "provenance", "Missing provenance")
    require(records[0]["baseSha256"] == "d8e57c5723dc008cdc94ab63e70630edf5b61566b9c4fd8727ba2e85f5e94288", "Wrong original APK")
    require(not any(record.get("type") == "error" for record in records), "Probe reported an error")
    events = [record["payload"] for record in records if "sequence" in record.get("payload", {})]
    require(events and events[0]["kind"] == "start" and events[-1]["kind"] == "stop", "Incomplete recording")
    require([event["sequence"] for event in events] == list(range(len(events))), "Missing/reordered event")
    require(sum(event["kind"] == "start" for event in events) == 1, "Expected one recording interval")
    pending = {}
    rows = {"IGNITION": [], "UNIT_TURN": [], "DIRECT_DAMAGE": []}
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
        call = event["callId"]
        if kind.endswith("enter"):
            require(call not in pending, "Repeated open call")
            pending[call] = event
            continue
        require(call in pending, "Return without entry")
        entry = pending.pop(call)
        require(entry.get("effect") == event.get("effect") and entry["kind"].split("-")[0] == kind.split("-")[0], "Call/return mismatch")
        effect = entry.get("effect")
        if effect not in ("weapon-status", "unit-turn-end", "fire-damage"):
            continue
        before, after = entry["state"], event["state"]
        random_before, random_after = int(entry["rng"], 16), int(event["rng"], 16)
        if effect == "weapon-status":
            require(before["id"] == after["id"], "Ignition changed tile identity")
            require((before["unit"] is None) == (after["unit"] is None), "Ignition changed unit existence")
            if before["unit"] is not None:
                require(before["unit"]["pointer"] == after["unit"]["pointer"], "Ignition changed unit identity")
                require(before["unit"]["general"] == after["unit"]["general"], "Ignition changed general")
            values = [entry["argument"], before["world"][0], int(before["construction"] is not None), before["vegetation"], before["fire"],
                      *unit_values(before["unit"]), random_before, event["result"], after["fire"],
                      0 if after["unit"] is None else after["unit"]["words"][11], random_after]
            rows["IGNITION"].append(values)
        else:
            require(before["pointer"] == after["pointer"], "Fire consumer changed unit identity")
            require(before["words"][1] == after["words"][1], "Fire consumer changed maximum HP")
            values = [entry["argument"], before["words"][0], before["words"][1], before["words"][11], before["words"][2], before["flags"][2], random_before,
                      after["words"][0], after["words"][11], after["words"][2], after["flags"][2], random_after]
            rows["UNIT_TURN" if effect == "unit-turn-end" else "DIRECT_DAMAGE"].append(values)
    require(not pending, "Incomplete natural calls")
    require(rows["IGNITION"] and rows["UNIT_TURN"], "Missing ignition or turn evidence")
    initial = next((event["tiles"] for event in events if event.get("tiles")), None)
    require(initial and len({tile["id"] for tile in initial}) == len(initial), "Missing/duplicate initial tiles")
    lines = ["EW4-FIRE-NATURAL 2", "TRACE " + hashlib.sha256(source.read_bytes()).hexdigest()]
    lines.append(f"INITIAL {len(initial)}")
    for tile in initial:
        unit = tile["unit"]
        fields = [tile["id"], tile["fire"], int(unit is not None),
                  0 if unit is None else unit["words"][11], 0 if unit is None else unit["flags"][1]]
        lines.append(" ".join(map(str, fields)))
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
    print("Exported natural fire observations with complete calls and RNG continuity")


if __name__ == "__main__":
    main()
