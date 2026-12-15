"""Display only previously unreported resource movements at handoff."""
from collections import Counter
import json
from pathlib import Path
import subprocess
import sys

here = Path(__file__).resolve().parent
if not __debug__:
    raise RuntimeError("assertions required")
if __name__ == "__main__":
    repo = Path(sys.argv[1])
    sys.path[:0] = [str(here), str(repo / "tools")]
from run147 import source
from state147 import read, table
from strategy_lab.commitments import Posting, reconcile


def run(q, assets, original, ending):
    data, _ = read(ending, original)
    inputs = [[k, h, ready, data[k]["F"][0].digest, path] for k, h, ready, _, _, path in source(original)]
    assert len(data) == len(inputs)
    raw = "".join("\t".join(row)+"\n" for row in inputs).encode()
    with (q / "postings.tsv").open("xb") as out:
        subprocess.run([q / "payments.exe", assets, ending / "states"], input=raw, stdout=out,
                       check=True, timeout=480)


def summary(q, control, ending):
    data, _ = read(ending, control)
    remaining = set(data)
    count = Counter()
    opened = None
    for t, k, *row in table(q / "postings.tsv"):
        g = data[k]
        row = list(map(int, row))
        if t == "B":
            assert opened is None
            remaining.remove(k)
            opened = k
            who, next_seat, *balances = row
            assert who == g["I"][0].seat and next_seat == g["F"][0].next
            names = ("gold", "ind", "food")
            assert balances == [getattr(r, v) for r in g["B"] for v in names]
            credits = [0, 0, 0]
            unit_cost = 0
            seen = set()
            start, end = g["B"]
            wallets = {}
            for name in names:
                wallets[name] = [Posting(x.tick, x.tick, (who, name), "pay" if amount > 0 else "credit", abs(amount))
                                 for x in g["A"] if (amount := getattr(x, name))]
            continue
        assert k == opened
        if t == "D":
            event, donor, recipient, money, industry = row
            count["aid_events"] += 1
            if who in (donor, recipient):
                count["aid_to_actor"] += 1
                assert who == recipient and donor == next_seat
                credits[0] += money
                credits[1] += industry
        elif t == "U":
            uid, sector, tile, hp = row
            assert uid not in seen and hp > 0 and tile >= 0
            seen.add(uid)
            # Read the actual restored amounts, rounding per unit as in
            # settle_theater_support. Industrial costs are not pooled.
            expense = (hp + 2) // 3
            unit_cost += expense
            wallets["ind"].append(Posting(end.tick, ("repair", uid), (who, "ind"), "pay", expense))
            count["replacements"] += hp
            count["units"] += 1
        else:
            assert t == "F"
            for name, income in zip(names, credits, strict=True):
                if income:
                    wallets[name].append(Posting(end.tick, "received", (who, name), "credit", income))
                report = reconcile((who, name), getattr(start, name), wallets[name])
                assert report.free == getattr(end, name) and not report.held and not report.in_transit
                count["accounts"] += 1
            count.update(receipts=1, gold_credit=credits[0], ind_credit=credits[1], workshop=unit_cost,
                         with_support=int(unit_cost > 0), with_aid=int(any(credits)),
                         both=int(bool(unit_cost and any(credits))))
            opened = None
    assert opened is None and not remaining
    return count


if __name__ == "__main__":
    if sys.argv[2] == "read":
        run(*map(Path, sys.argv[3:]))
    else:
        out = summary(*map(Path, sys.argv[2:5]))
        with Path(sys.argv[5]).open("x", encoding="utf-8", newline="\n") as f:
            json.dump(out, f, sort_keys=True, indent=2)
            f.write("\n")
