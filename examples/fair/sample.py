"""Play one fair or compare the two public message protocols."""
import argparse
import csv
from dataclasses import asdict
import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from market import Day, Fair, Market  # noqa: E402
from planner import decide, project  # noqa: E402


def load_days(path=HERE / "days.tsv"):
    result = {}
    with path.open(encoding="utf8", newline="") as stream:
        reader = csv.reader(stream, delimiter="\t")
        if next(reader, []) != ("market bulletin effort1 effort2 outside1 outside2 sales1 sales2").split():
            raise ValueError("bad day schema")
        for name, *numbers in reader:
            bulletin, e1, e2, o1, o2, s1, s2 = map(int, numbers)
            day = Day(bulletin, (e1, e2), (o1, o2), (s1, s2))
            result.setdefault(name, []).append(day)
    if not result or any(not k or len(days) != 6 for k, days in result.items()):
        raise ValueError("each market needs exactly six atoms")
    return {k: tuple(days) for k, days in result.items()}


def play(market, day, policy, disclose):
    fair = Fair(market, day, disclose=disclose)
    message = fair.invite(policy.offer)
    return message, fair.deploy(message, policy.respond(message))


def sample(market, day, *, reuse=False):
    table = project(market, reuse=reuse)
    result = {"market": market.name, "treasury": market.treasury, "wages": market.wages,
              "projections": table.nodes}
    if reuse:
        result["composed"] = table.composed
    for public in (False, True):
        choice = decide(table, public)
        message, settled = play(market, day, choice.first, public)
        result["bulletin" if public else "reply"] = {
            "value": str(choice.score), "ties": len(choice.best), "thresholds": choice.probes,
            "plan": asdict(choice.first), "message": asdict(message), "outcome": asdict(settled),
            "realized_gain": settled.gain(market)}
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--days", type=Path, default=HERE / "days.tsv")
    parser.add_argument("--market", default="delta")
    parser.add_argument("--cash", type=int, default=8)
    parser.add_argument("--wages", type=int, nargs=2, default=(3, 4))
    parser.add_argument("--day", type=int, choices=range(1, 7), default=1,
                        help="Realized atom for settlement only. Does not enter planning.")
    parser.add_argument("--reuse", action="store_true", help="Reuse paid independent crew effects.")
    args = parser.parse_args()
    days = load_days(args.days)
    if args.market not in days:
        parser.error("unknown market")
    selected = Market(args.market, args.cash, tuple(args.wages), days[args.market])
    print(json.dumps(sample(selected, args.day - 1, reuse=args.reuse), indent=2))
