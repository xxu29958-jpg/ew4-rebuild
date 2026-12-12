"""Audit exported observations. These checks do not prescribe play outcomes."""

import csv
import statistics
from collections import defaultdict
from pathlib import Path


HERE = Path(__file__).resolve().parent


def read(name):
    with (HERE / name).open(encoding="utf-8", newline="") as stream:
        yield from csv.DictReader(stream, delimiter="\t")


def need(value, why):
    if not value:
        raise ValueError(why)


def index_by(rows, *keys):
    result = {}
    for row in rows:
        key = tuple(row[k] for k in keys)
        need(key not in result, f"duplicate {key}")
        result[key] = row
    return result


def total(rows, field):
    return sum(int(r[field]) for r in rows)


def difference(a, b, direction):
    denominator = direction + "_obs"
    numerator = direction + "_reply"
    if min(int(r[denominator]) for r in (a, b)) == 0:
        return None
    return 100 * (int(b[numerator]) / int(b[denominator]) - int(a[numerator]) / int(a[denominator]))



def check_context(rows, dispatch, context, side):
    world = []
    for pair in rows:
        row = pair[side]
        key = tuple(row[k] for k in ("study", "cap", "case", "arm"))
        focal, all_ai = dispatch[key], context[key]
        world.append(all_ai)
        for k in ("shared", "side", "isolated_round_units"):
            need(row[k] == all_ai[k], (key, k))
        for k in ("pairs", "linked", "contact", "mutual", "exact_retort"):
            need(0 <= int(focal[k]) <= int(all_ai[k]), (key, k))
        for record in (focal, all_ai):
            need(int(record["mutual"]) <= int(record["contact"]) <= int(record["pairs"]), key)
            need(int(record["mutual"]) <= int(record["linked"]) <= int(record["pairs"]), key)
        overlap = int(all_ai["focus_linked_contact"])
        need(int(focal["mutual"]) <= overlap <= min(int(focal["linked"]), int(focal["contact"])), key)
        need(0 < int(all_ai["unit_rounds"]), key)
        need(0 <= int(all_ai["isolated_round_units"]) <= int(all_ai["unit_rounds"]), key)
    iso, units = total(world, "isolated_round_units"), total(world, "unit_rounds")
    print("  all AI", world[0]["arm"], *(f"{k}={total(world, k)}" for k in
                                      ("pairs", "linked", "contact", "mutual", "exact_retort")))
    print(f"  focal overlap={total(world, 'focus_linked_contact')} isolation={iso}/{units} ({100*iso/units:.2f}%)")
    return [100 * int(r["isolated_round_units"]) / int(r["unit_rounds"]) for r in world]


def check_pairs():
    data = index_by(read("pairs.tsv"), "study", "cap", "case", "side")
    dispatch = index_by(read("dispatch.tsv"), "study", "cap", "case", "arm")
    context = index_by(read("context.tsv"), "study", "cap", "case", "arm")
    need(context.keys() == dispatch.keys(), "dispatch/context mismatch")
    settings = index_by(read("settings.tsv"), "study", "arm")
    owners = index_by(read("ownership.tsv"), "cap", "name", "arm")
    need(len(owners) == 24 and len(dispatch) == 48 and len(settings) == 6, "incomplete tables")
    grouped = defaultdict(list)
    for (study, cap, case, side), row in data.items():
        need(side in ("a", "b"), "unknown arm")
        need((study, row["arm"]) in settings, "no settings")
        need(int(row["dir_active"]) <= int(row["dir_bound"]) <= int(row["dir_assignments"]), case)
        for direction in ("in", "out"):
            need(0 <= int(row[direction + "_reply"]) <= int(row[direction + "_obs"]), case)
        need((settings[study, row["arm"]]["options"] == "standard") == (side == "a"), case)
        need(len(bytes.fromhex(row["initial_sha256"])) == 32, case)
        need(0 <= int(row["recovered5"]) <= int(row["observable5"]) <= int(row["lost"]), case)
        if study == "A19":
            need(owners[cap, case, row["arm"]]["lim"] == row["shared"], case)
        if side == "b":
            continue
        other = data[study, cap, case, "b"]
        need(row["initial_sha256"] == other["initial_sha256"] and row["seat"] == other["seat"], case)
        common = min(int(cap), int(row["completed"]), int(other["completed"]))
        need(int(row["shared"]) == int(other["shared"]) == common, case)
        grouped[study, cap].append((row, other))
    need(len(grouped) == 6 and len(data) == 72, "incomplete export")
    for (study, cap), pairs in grouped.items():
        need(len(pairs) == 6, "missing country/seed")
        a, b = zip(*pairs)
        print(f"{study} {cap}  shared={total(a,'shared')}")
        for direction in ("in", "out"):
            diffs = [difference(x, y, direction) for x, y in pairs]
            valid = [d for d in diffs if d is not None]
            print(f"  {direction}  mean={statistics.mean(valid):+.3f} pp  n={len(valid)}")
            for (x, _), d in zip(pairs, diffs):
                print(f"    {x['case']}  {d:+.2f}" if d is not None else "    no exposure")
        for key in ("atleast3", "atleast4", "dir_active", "dir_arrived", "isolated_round_units", "strength"):
            print(f"  {key}  {total(a,key)} -> {total(b,key)}")
        if study == "A19":
            for rows in (a, b):
                events = [owners[cap, t["case"], t["arm"]] for t in rows]
                print(" ", rows[0]["arm"], *(f"{k}={total(events,k)}" for k in
                                            ("foreign_hold", "seen_lost", "gain")))
        if study != "A13":
            old, new = (check_context(pairs, dispatch, context, i) for i in (0, 1))
            print(f"  isolated share mean change={statistics.mean(y-x for x,y in zip(old,new)):+.3f} pp")
            for rows in (a, b):
                points = [dispatch[study, cap, t["case"], t["arm"]] for t in rows]
                need(all(p["shared"] == r["shared"] for p, r in zip(points, rows)), study)
                print(" ", rows[0]["arm"], *(f"{k}={total(points,k)}" for k in
                                         ("cross_res", "zone_in", "pairs", "linked", "contact", "mutual", "exact_retort")))


def main():
    check_pairs()
    checks = list(index_by(read("followup.tsv"), "case", "step").values())
    need(len(checks) == 14, "incomplete follow-up export")
    for r in checks:
        need(r["different_ticks"] == "0" and r["end_equal"] == r["end_rng"] == "1", r["case"])
    print("Follow-up queue", len(checks), "cases,", total(checks, "ticks"), "aligned ticks")
    costs = index_by(read("cost.tsv"), "device", "arm")
    for device in ("win24", "dev24"):
        for arm in ("0", "1"):
            r = costs[device, arm]
            q = [float(r[key]) for key in ("p50_us", "p95_us", "p99_us", "max_us")]
            need(q == sorted(q) and q[0] >= 0 and int(r["n"]) > 0, device)
    ledger = index_by(read("funding.tsv"), "national", "arm")
    need(len(ledger) == 18, "incomplete funding export")
    for (amount, arm), r in ledger.items():
        need(arm in ("0", "1") and r["issued"] == ledger[amount, "0"]["issued"], amount)
        need(total([r], "national") + int(r["income"]) ==
             sum(int(r[k]) for k in ("s0", "s1", "s2", "reserve")), "ledger mismatch")
    print("Checked the recorded samples. No battle was simulated.")


if __name__ == "__main__":
    main()
