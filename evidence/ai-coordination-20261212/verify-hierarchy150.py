"""Check the public decompositions. Raw games are not required or assumed."""
from collections import Counter
from pathlib import Path
import json

if not __debug__:
    raise RuntimeError("enable assertions")
here = Path(__file__).resolve().parent


def read(name):
    return json.loads((here / name).read_text(encoding="utf8"))


overall, scores, money = (read(name) for name in ("compare150.json", "scores151.json", "money151.json"))
counts = overall["orders"]["counts"]
assert counts["no_support"] + counts["scores"] == counts["legal"] == 3741
assert len(scores["pairs"]) == counts["only_one_assignment"] == 29
ranks = Counter()
seen = set()
for pair in scores["pairs"]:
    k = (pair["input"], pair["actor"])
    assert k not in seen and pair["assigned"] != pair["other"]
    seen.add(k)
    parts = pair["parts"]
    assert len(parts) == 14 and abs(sum(parts) - pair["opening"]) < 1e-6
    assert abs(parts[-1]) <= 1
    ranks.update(pairs=1, positive=pair["score"] > 0, negative=pair["score"] < 0, tied=pair["score"] == 0,
                 one_selected=pair["actual"] in (pair["assigned"], pair["other"]),
                 selected_with=pair["actual"] == pair["assigned"],
                 different_first=pair["score"] != pair["opening"], commander_changed=parts[0] != 0,
                 large=abs(parts[0]) >= 60, coalition_changed=parts[1] != 0)
    if abs(parts[0]) >= 60:
        assert pair["leader"] == 702 and pair["sector"] == 6
assert dict(ranks) == scores["totals"]
finance = overall["orders"]["money"]
assert money["with_support"] + money["with_aid"] - money["both"] == finance["unassigned_changes"]
assert money["accounts"] == 3 * money["receipts"] == 3 * (counts["tree"] + counts["common_panels"])
assert money["gold_credit"] + finance["noncommand_gold"] == 0
assert money["workshop"] - money["ind_credit"] == finance["noncommand_industry"]
relay = overall["relay"]
assert relay["accounts"]["reconciliations"] == 2 * relay["counts"]["decisions"]
assert relay["counts"]["vs_winner"] == sum(relay["counts"][f"gap_{i}"] for i in range(3))
print("Confirmed public aggregates, 29 matched assignments and settlement arithmetic.")
