"""Compare a read-only original round witness with ew4-compare-reference-round output.

The witness is an observation, never a replacement for the C++ starting position.
Missing fields, additional fields, changed commands and changed RNG consumption fail.
"""
import argparse
import json
from pathlib import Path


def read_rows(path):
    return [line.split("\t") for line in path.read_text().splitlines() if line]


def validate(events_path, replay):
    messages = [json.loads(line) for line in events_path.read_text(encoding="utf8").splitlines()]
    errors = [message for message in messages if message.get("type") == "error"]
    if errors:
        raise ValueError("Original observer reported errors: " + str(errors))
    events = [message["payload"] for message in messages if message.get("type") == "send"]
    positions = [event for event in events if event.get("event") == "position"]
    if [position["phase"] for position in positions] != ["before-round", "after-round"]:
        raise ValueError("Expected exactly one before/after position pair")
    first, last = positions
    if first["map"] != last["map"] or first["battle"] != last["battle"]:
        raise ValueError("Original battle identity changed")
    counts = []
    for name, position in zip(("before", "after"), positions):
        if position["rngBefore"] != position["rngAfter"]:
            raise ValueError("Original snapshot crossed a rule update")
        rows = read_rows(replay / (name + ".tsv"))
        actual = {row[0]: list(map(int, row[1:])) for row in rows}
        expected = {key: list(map(int, values)) for key, values in position["fields"].items()}
        if len(actual) != len(rows):
            raise ValueError("Duplicate replay snapshot key")
        differences = [key for key in sorted(actual.keys() | expected.keys())
                       if actual.get(key) != expected.get(key)]
        if differences:
            raise ValueError(name + " differs: " + ", ".join(differences))
        counts.append(dict(boundary=name, keys=len(actual), values=sum(map(len, actual.values()))))
    if last["fields"]["round"][0] != first["fields"]["round"][0] + 1:
        raise ValueError("Original did not complete exactly one round")
    start, finish = events.index(first), events.index(last)
    interval = events[start + 1:finish]
    commands = [event for event in interval if event.get("event") == "submit"]
    original = []
    for event in commands:
        kind, card, source, target, offer = event["command"]
        if kind == 5:
            continue  # Country advance, separate from the AI action sequence.
        if kind not in (1, 3):
            raise ValueError("This witness needs a comparator for command " + str(kind))
        # Card/offer are unused stack contents for move/attack. The original
        # observer records relationship groups, not country record ordinals.
        original.append([kind, event["country"], source, target, event["instant"], int(event["battleRandom"])])
    actual = []
    for row in read_rows(replay / "commands.tsv"):
        if row[0] != "command":
            raise ValueError("Invalid command record")
        country, kind, card, source, target, offer, instant, rng = map(int, row[1:])
        group = first["fields"][f"country/{country}/flags"][0]
        actual.append([kind, group, source, target, instant, rng])
    if not original or actual != original:
        raise ValueError("AI submission sequence differs")
    if any(event.get("event") == "platform_seed" for event in interval):
        raise ValueError("Observed platform reseed requires explicit replay support")
    draws = [event["value"] for event in interval if event.get("event") == "platform_draw"]
    actual_draws = []
    for row in read_rows(replay / "platform-consumed.tsv"):
        if row[0] != "draw" or len(row) != 2:
            raise ValueError("Invalid platform draw record")
        actual_draws.append(int(row[1]))
    if actual_draws != draws:
        raise ValueError("Platform random consumption differs")
    return dict(passed=True, snapshots=counts, ai_commands=len(original), platform_draws=len(draws),
                command_fields=["kind", "relationship_group", "source", "target", "instant", "battle_rng"],
                scope="Observed battlefield/country fields and one natural original AI round; not all game state or all scenarios")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("events", type=Path)
    parser.add_argument("replay", type=Path)
    parser.add_argument("report", type=Path)
    args = parser.parse_args()
    if args.report.exists():
        parser.error("Report exists; preserve previous evidence")
    try:
        report = validate(args.events, args.replay)
    except (ValueError, KeyError, IndexError, OSError) as error:
        report = dict(passed=False, error=str(error))
    args.report.write_text(json.dumps(report, indent=2), encoding="utf8")
    print(json.dumps(report))
    raise SystemExit(0 if report["passed"] else 1)
