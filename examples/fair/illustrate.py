"""Write a self-contained offline comparison with no active file or network access."""
import argparse
import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from audit import check, expand, nested  # noqa: E402
from market import Market  # noqa: E402
from planner import UNIT, decide, project  # noqa: E402
from sample import load_days  # noqa: E402


def record(market):
    table = project(market)
    options = []
    for offer, study in table.offers:
        rows = list(expand(offer, study))
        blind = [r for r in rows if r[2]]
        # Maximize the original objective among ties after locally filtering every reaction.
        local = max(blind, key=lambda r: (nested(r[1], study, False), r[1].score))
        choices = (max(blind, key=lambda r: r[1].score), max(rows, key=lambda r: r[1].score), local)
        item = {"stall": offer.stall, "fee": offer.fee,
                "accepted": [o.signal[0] for o in study.observations], "choices": []}
        for _, score, _, actions in choices:
            reactions = {signal: a for (signal, _), a in zip(study.menus, actions, strict=True)}
            item["choices"].append({"score": score.score, "net": [n // UNIT for n in score.values],
                                    "crew": [reactions[o.signal] for o in study.observations],
                                    "tail": [bool(p) for p in score.mass]})
        options.append(item)
    for mode in (False, True):
        best = decide(table, mode)
        row = max(options, key=lambda x: x["choices"][mode]["score"])
        check((row["stall"], row["fee"], row["choices"][mode]["score"]) ==
              (best.first.offer.stall, best.first.offer.fee, best.score * UNIT), "viewer optimum")
    return {"used": table.nodes, "cash": market.treasury, "wages": market.wages, "offers": options}


def render():
    data = {}
    for name, days in load_days().items():
        data[name] = {"days": [vars(d) for d in days],
                      "cases": [[record(Market(name, cash, wages, days)) for cash in range(11)]
                                for wages in ((3, 4), (2, 2), (6, 1))]}
    template = (HERE / "fair.html.in").read_text(encoding="utf8")
    check(template.count("@FAIR_DATA@") == 1, "missing data slot")
    payload = json.dumps(data, separators=(",", ":")).replace("<", r"\u003c")
    return template.replace("@FAIR_DATA@", payload)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    target = parser.parse_args().output
    html = render()
    with target.open("x", encoding="utf8", newline="\n") as handle:
        handle.write(html)
