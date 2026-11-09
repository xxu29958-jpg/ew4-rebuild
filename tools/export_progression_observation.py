"""Extract numerical unit-effect observations; never execute the rule under test."""
import argparse
import hashlib
import json
from pathlib import Path


def require(condition, message):
    if not condition:
        raise ValueError(message)


def progression(unit):
    words = unit["words"]
    return [words[0], words[1], words[5], words[6]]


def map_rows(tiles):
    rows = [[tile["id"], *progression(tile["unit"])] for tile in tiles if tile["unit"]]
    require(len({row[0] for row in rows}) == len(rows), "Duplicate occupied tile")
    return rows


def export(source):
    messages = [json.loads(line)["message"] for line in source.read_text(encoding="utf-8").splitlines()]
    require(not any(message.get("type") == "error" for message in messages), "Observer reported an error")
    require(messages and messages[0].get("kind") == "provenance", "Missing observer provenance")
    require(messages[0]["baseSha256"] == "d8e57c5723dc008cdc94ab63e70630edf5b61566b9c4fd8727ba2e85f5e94288",
            "Wrong original APK")
    records = [message["payload"] for message in messages if message.get("type") == "send"]
    data = [record for record in records if "sequence" in record]
    require([record["sequence"] for record in data] == list(range(len(data))), "Noncontiguous observation sequence")
    require(data[-1]["kind"] == "stop", "Recording was not stopped")
    preparations = [record for record in data if record["kind"] == "battle-enter" and record["offset"] == "0x81820"]
    applications = [record for record in data if record["kind"] == "battle-leave" and record["offset"] == "0x81e70"]
    require(preparations and len(preparations) == len(applications), "Incomplete natural attacks")
    for prepare, application in zip(preparations, applications):
        require(prepare["exchange"] == application["exchange"] and prepare["sequence"] < application["sequence"],
                "Attack/application ordering differs")
        require(len(prepare["tiles"]) == 441 and len(application["tiles"]) == 441, "Incomplete active map")
    leaves = {}
    for record in data:
        if record["kind"] == "effect-leave":
            require(record["callId"] not in leaves, "Duplicate effect exit")
            leaves[record["callId"]] = record
    events = []
    for record in data:
        if record["kind"] != "effect-enter" or record["effect"] not in ("unit-damage", "veteran-damage"):
            continue
        require(record["callId"] in leaves, f"Missing effect exit for call {record['callId']}")
        leave = leaves[record["callId"]]
        require(leave["effect"] == record["effect"] and leave["exchange"] == record["exchange"], "Mismatched effect exit")
        require(leave["sequence"] > record["sequence"] and leave["rng"] == record["rng"], "Unexpected unit-effect RNG")
        before, after = record["state"], leave["state"]
        require(before["pointer"] == after["pointer"] and before["definition"] == after["definition"], "Unit changed identity")
        kind = "DAMAGE" if record["effect"] == "unit-damage" else "EXPERIENCE"
        events.append([kind, before["definition"][1], int(before["general"] is not None), record["argument"],
                       *progression(before), *progression(after), leave["result"]])
    require(events, "No observed unit effects")
    lines = ["EW4-UNIT-PROGRESSION 1", "TRACE " + hashlib.sha256(source.read_bytes()).hexdigest()]
    for name, rows in [("LOADED", map_rows(preparations[0]["tiles"])), ("EVENTS", events),
                       ("SAVED", map_rows(applications[-1]["tiles"]))]:
        lines.append(f"{name} {len(rows)}")
        lines.extend(" ".join(map(str, row)) for row in rows)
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
    print("Exported natural unit effects and live/save comparison fields")


if __name__ == "__main__":
    main()
