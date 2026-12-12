"""Cross-check the published 120-round aggregates. No outcome is required."""
from collections import Counter
from pathlib import Path
import csv


def rows(name):
    path = Path(__file__).with_name(f"pairs27-{name}.tsv")
    with path.open(encoding="utf-8-sig", newline="") as stream:
        return list(csv.DictReader(stream, delimiter="\t"))


def verify():
    windows = [w for w in rows("windows") if w["build"] == "36ab5a7"]
    fronts = rows("fronts")
    assert len(windows) == 3
    checked = 0
    for w in windows:
        span = (w["first"], w["last"])
        pairs = [p for p in fronts if p["window"] == "-".join(span)]
        countries = {}
        for source in ("seats", "resources"):
            selected = [r for r in rows(source) if (r["first"], r["last"]) == span]
            assert len(selected) == len({r["country"] for r in selected}) == 32
            for r in selected:
                countries.setdefault(r["country"], {}).update(r)
        assert len(countries) == 32
        totals = {k: Counter() for k in countries}
        seen = set()
        for p in pairs:
            key = frozenset((p["a"], p["b"]))
            assert len(key) == 2 and key not in seen
            seen.add(key)
            assert 0 <= int(p["both"]) <= min(int(p[k + "_attacks"]) for k in "ab")
            for attack, defend in (("a", "b"), ("b", "a")):
                own, other = totals[p[attack]], totals[p[defend]]
                fields = {k[2:]: int(v) for k, v in p.items() if k.startswith(attack + "_")}
                assert all(v >= 0 for v in fields.values())
                assert fields["target_kills"] <= fields["attacks"]
                assert fields["attacker_deaths"] <= fields["attacks"]
                own["attacks"] += fields["attacks"]
                other["received"] += fields["attacks"]
                own["cleared"] += fields["target_kills"]
                other["lost_as_target"] += fields["target_kills"]
                own["hits_taken"] += fields["counter_loss"]
                other["hits_taken"] += fields["direct_loss"]
                other["kills_on_counter"] += fields["attacker_deaths"]
        for name, c in countries.items():
            for col in ("attacks", "received", "cleared", "lost_as_target", "hits_taken", "kills_on_counter"):
                assert int(c[col]) == totals[name][col], (span, name, col)
            for label, start, adds, losses in (
                    ("units", "starting_units", "units_created", "units_removed"),
                    ("cities", "starting_cities", "gains", "losses")):
                assert int(c[label]) == int(c[start]) + int(c[adds]) - int(c[losses]), (span, name, label)
        for a, b in (("attacks", "attacks"), ("cleared", "cleared"),
                     ("isolated_units", "isolated"), ("defeated", "alive")):
            value = sum(int(r[a]) for r in countries.values())
            assert (32 - value if b == "alive" else value) == int(w[b]), (span, a)
        checked += int(w["attacks"])
        print(*span, len(pairs), "pairs,", sum(int(p["both"]) for p in pairs), "mutual pair-rounds")
    print(checked, "attacks reconciled across both sides")


if __name__ == "__main__":
    verify()
