"""Reconcile a decision-local reuse experiment without starting any matches."""
from __future__ import annotations

import argparse
from collections import Counter
import csv
import hashlib
import io
import itertools
import json
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
FIELDS = ("turn side view history history_bill slot sequence won jobs status bill first_hit tail_hit paid "
          "arrivals value1 state1 traffic1 demand1 reaction value2 state2 traffic2 demand2 "
          "reply value3 state3 traffic3 demand3").split()
CONTEXT = "network map_key source model config seed first final".split()
SEQUENCES = [",".join(map(str, p)) for p in itertools.permutations(range(3))]
FIXTURE = "029344f750d44db3fd457d5a4f6bfbe0a6b137e34d6981fff6281aacd29124cb"


def require(valid, reason):
    if not valid:
        raise ValueError(reason)


def normalized(path):
    return path.read_bytes().replace(b"\r\n", b"\n")


def sha(data):
    return hashlib.sha256(data).hexdigest()


def rows(lines, schema=None):
    table = csv.DictReader(lines, delimiter="\t", strict=True)
    require(table.fieldnames and len(set(table.fieldnames)) == len(table.fieldnames), "columns")
    if schema:
        require(table.fieldnames == schema, "schema")
    for r in table:
        require(None not in r and all(r.values()), "partial record")
        yield r


def jobs(value):
    m = tuple(map(int, value.split(",")))
    require(len(m) == 3 and all(-1 <= i < 40 for i in m) and ",".join(map(str, m)) == value, "job")
    return m


def decision(batch, turn, command, history=None):
    depth = min(3, 16 - turn)
    key = f"value{depth}"
    require(len(batch) >= 6 and [r["sequence"] for r in batch[:6]] == SEQUENCES, "lost priority")
    base = max(batch[:6], key=lambda r: int(r[key]))
    slot_values = {}
    best, previous = base, None
    early = complete = prior = added = rejected = equal = 0
    for i, r in enumerate(batch):
        require(int(r["slot"]) == i and r["won"] in ("0", "1"), "slot")
        require([r["turn"], r["side"], r["view"], *r["history"].split(",")] == command[:6], "context")
        require(r["history_bill"] == base["history_bill"] and int(r["history_bill"]) >= 0, "invoice")
        if history:
            require(r["history_bill"] == history["bill"], "historic price")
        m = jobs(r["jobs"])
        if i >= 6:
            require(i - 6 < min(early, complete), "unfunded slot")
            require(r["sequence"] == "-" and m not in slot_values and
                    sum(a != b for a, b in zip(jobs(base["jobs"]), m, strict=True)) == 1, "substitution")
        active = [n for n in m if n >= 0]
        require((len(active) != len(set(active))) == (r["status"] == "duplicate"), "duplicate")
        if r["status"] != "accepted":
            require(i >= 6 and r["status"] in ("duplicate", "dock_capacity", "cash"), "invalid rejection")
            require(r["bill"] == "-1" and all(r[k] == "0" for k in ("won", "first_hit", "tail_hit", "paid"))
                    and all(r[k] == "-" for k in FIELDS[14:]), "rejected transition")
            rejected += 1
            slot_values[m] = None
            continue
        for j in range(3):
            step = [r[k] for k in FIELDS[14 + 5*j:19 + 5*j]]
            if j >= depth:
                require(step == ["-"] * 5, "past termination")
            else:
                if j:
                    jobs(step[0])
                else:
                    require(int(step[0]) >= 0, "arrival count")
                int(step[1])
                require(all(0 <= int(x) < 2**64 for x in step[2:]), "fingerprint")
        require(int(r["bill"]) >= 0, "negative price")
        if r["jobs"] == r["history"]:
            require(r["bill"] == r["history_bill"], "same order price")
        repeat = m in slot_values
        # Check reported identities against the immediately preceding paid or
        # reused observation. C++ compares the full state, never its digest.
        adjacent = previous is not None and previous["state1"] == r["state1"]
        require((r["first_hit"], r["tail_hit"]) == (str(int(repeat)), str(int(adjacent))), "reuse")
        image = (r["bill"], *(r[f] for f in FIELDS[14:]))
        require(not repeat or slot_values[m] == image, "changed duplicate")
        if adjacent:
            require(all(r[f] == previous[f] for f in FIELDS[17:]), "different continuation")
        slot_values[m] = image
        previous = r
        cost = (not repeat) + (depth - 1) * (not adjacent)
        require(int(r["paid"]) == cost, "charge")
        if i < 6:
            early += repeat
            complete += adjacent and depth == 3
            prior += cost
        else:
            added += cost
            equal += r[key] == base[key]
            if int(r[key]) > int(best[key]):
                best = r
    require(sum(int(r["won"]) for r in batch) == 1 and best["won"] == "1", "winner or tie")
    require(prior + added <= depth * 6, "overspent")
    changed = best is not base
    old, new = (p["jobs"] == p["history"] for p in (base, best))
    return dict(turn=turn, side=int(base["side"]), view=base["view"], history=base["history"],
                before=base["jobs"], after=best["jobs"], score0=int(base[key]), score1=int(best[key]),
                reaction=best["reaction"], reply=best["reply"], baseline=depth*6, paid=prior, paid_extra=added,
                saved_first=early, saved_full=complete, slots=min(early, complete), tested=len(batch)-6,
                rejected=rejected, tied=equal, changed=int(changed), matched_before=int(old), matched_after=int(new),
                newly_matched=int(changed and new), lost_match=int(changed and old))


def checksum(data):
    value = 14695981039346656037
    for x in data:
        value = (value ^ x) * 1099511628211 % (1 << 64)
    return value


def recorded(request, signature, expected=None, actions=None):
    heading, identity, *commands = request.decode("ascii").splitlines()
    name, source, left, right = heading.split()
    rules, network, cfg, seed, first, count = identity.split()
    require(rules == "relay.1" and int(count) == 16 and len(commands) == 18, "journal")
    meta = dict(zip(CONTEXT, signature.split(), strict=True))
    require(meta == dict(network=name, source=source, model=meta["model"], map_key=network, seed=seed,
                         config=cfg, first=first, final=commands[-2].split()[1]), "identity")
    key = "/".join((rules, source, meta["model"], left, right, "96"))
    require(cfg == str(checksum(key.encode("ascii"))), "wrong rules, policy, program or model")
    require(str(checksum(("\n".join([identity, *commands[:-1]]) + "\n").encode("ascii"))) == commands[-1],
            "bad journal checksum")
    if expected:
        require(all(expected[k] == meta[k] for k in CONTEXT), "incorrect model or archive")
    orders = [instruction.split() for instruction in commands[:16]]
    for turn, cmd in enumerate(orders):
        require(len(cmd) == 11 and turn == int(cmd[0]) and int(cmd[1]) == int(first) ^ (turn & 1), "order")
        if actions:
            a = actions[turn]
            require([a["turn"], a["side"], a["view"], *a["loads"].split(","),
                     *(a[k] for k in ("before", "after", "traffic", "demand", "arrivals"))] == cmd, "history")
    return meta, orders


def reconcile(request, data, expected=None, actions=None):
    signature, schema, *proposals = data.decode("ascii").splitlines()
    _, orders = recorded(request, signature, expected, actions)
    groups = itertools.groupby(rows([schema, *proposals], FIELDS), key=lambda r: int(r["turn"]))
    result = []
    for turn, ((t, batch), cmd) in enumerate(zip(groups, orders, strict=True)):
        require(turn == t, "out of order")
        result.append(decision(list(batch), t, cmd, actions[turn] if actions else None))
    return result


def run(exe, maps, request, *, negative=False, responses=False, scenarios=False):
    require(not (responses and scenarios), "select one diagnostic")
    args = [exe.resolve(), maps.name] + (["--responses"] if responses else ["--scenarios"] if scenarios else [])
    p = subprocess.run(args, cwd=maps.parent, input=request, capture_output=True, timeout=15)
    if negative:
        require(p.returncode == 1 and p.stderr and not p.stdout, "invalid case accepted")
        return
    require(p.returncode == 0 and not p.stderr, p.stderr.decode("utf8", "replace")[:128] or "run")
    return p.stdout.replace(b"\r\n", b"\n")


GRID = ("turn view arm nodes jobs value1 state1 reaction value2 state2 reply value3 state3 "
        "pressure recovery best worst").split()


def response_request(request, changes):
    first, body = request.split(b"\n", 1)
    orders = [f"{r['turn']} {r['before']} {r['after']}".replace(",", " ") for r in changes]
    return first + b"\n" + "\n".join([str(len(orders)), *orders, ""]).encode() + body


def minimax(branches, proposal):
    require(branches, "missing response")
    for key in ("value1", "state1", "reaction", "value2", "state2", "reply", "value3", "state3"):
        require(branches[0][key] == proposal[key], "different first path")
    groups = [(m, list(group)) for m, group in itertools.groupby(branches, key=lambda b: b["reaction"])]
    require(1 <= len(groups) <= 2 and len({k for k, _ in groups}) == len(groups), "reaction count")
    nodes = 1 + len(groups) + len(branches)
    selected = []
    for reaction, replies in groups:
        jobs(reaction)
        require(1 <= len(replies) <= 2 and len({b["reply"] for b in replies}) == len(replies), "reply count")
        top = min(replies, key=lambda b: (-int(b["value3"]), jobs(b["reply"])))
        for b in replies:
            require(all(b[k] == proposal[k] for k in ("turn", "view", "jobs", "value1", "state1")), "first dispatch")
            require(int(b["nodes"]) == nodes <= 7 and b["best"] == str(int(b is top)), "binding or cost")
            require(all(b[k] == top[k] for k in ("value2", "state2")), "reaction mismatch")
            loss = max(0, int(b["value1"]) - int(b["value2"]))
            recovered = min(loss, max(0, int(b["value3"]) - int(b["value2"])))
            require((loss, recovered) == (int(b["pressure"]), int(b["recovery"])), "pressure")
        selected.append(top)
    worst = min(selected, key=lambda b: int(b["value3"]))
    require(all(b["worst"] == str(int(b["reaction"] == worst["reaction"])) for b in branches), "worst")
    against_first = int(selected[0]["value3"])
    first_replies = min(int(row[0]["value3"]) for _, row in groups)
    return worst, first_replies, against_first


def response_table(changes, data, traced):
    source_id, *proposals = data.decode("ascii").splitlines()
    run_id, *leaves = traced.decode("ascii").splitlines()
    require(source_id == run_id, "mixed archives")
    lookup = {(int(r["turn"]), r["jobs"]): r for r in rows(proposals, FIELDS)}
    arms = itertools.groupby(rows(leaves, GRID), key=lambda b: (int(b["turn"]), int(b["arm"])))
    cases = [(r, arm, name) for r in changes for arm, name in enumerate(("before", "after"))]
    for (r, arm, name), (key, group) in zip(cases, arms, strict=True):
        require(key == (r["turn"], arm), "wrong pair")
        chosen, adversary, recovery = minimax(list(group), lookup[(r["turn"], r[name])])
        r[name + "_opp"] = adversary
        r[name + "_own"] = recovery
        r[name + "_bound"] = int(chosen["value3"])
        r[name + "_paid"] = int(chosen["nodes"])


def analyze(exe, maps, request, data, result, sink, name, saved):
    changes = [r for r in result if r["changed"]]
    for r in result:
        for k in ("before_opp", "before_own", "before_bound", "before_paid",
                  "after_opp", "after_own", "after_bound", "after_paid"):
            r[k] = "-"
    if changes:
        traced = (normalized(saved / (name + "-responses.tsv")) if saved else
                  run(exe, maps, response_request(request, changes), responses=True))
        response_table(changes, data, traced)
        if not saved and name == "demo":
            invalid_grid(changes, data, traced)
        if sink:
            (sink / (name + "-responses.tsv")).write_bytes(traced)


def invalid_grid(changes, data, traced):
    for column in ("arm", "nodes", "state1", "value2", "value3", "pressure", "recovery", "best", "worst"):
        lines = traced.splitlines()
        row = lines[2].split(b"\t")
        k = GRID.index(column)
        row[k] = str(int(row[k]) + 1).encode()
        lines[2] = b"\t".join(row)
        try:
            response_table([r.copy() for r in changes], data, b"\n".join(lines))
        except ValueError:
            continue
        raise ValueError(f"undetected {column} modification")


def source(directory):
    meta, = rows(normalized(directory / "results.tsv").decode("ascii").splitlines())
    commands = list(rows(normalized(directory / "actions.tsv").decode("ascii").splitlines()))
    require(len(commands) == 16, "actions")
    header = " ".join(meta[k] for k in ("network", "source", "left", "right"))
    request = (header + "\n").encode() + normalized(directory / "final.relay")
    return meta, commands, request


def totals(records):
    sums = Counter()
    keys = ("baseline paid paid_extra saved_first saved_full slots tested rejected tied changed "
            "matched_before matched_after newly_matched lost_match").split()
    for r in records:
        sums.update({k: r[k] for k in keys})
        if r["changed"]:
            a, b = r["before_bound"], r["after_bound"]
            sums["stronger" if b > a else "same" if b == a else "weaker"] += 1
            sums["response_cost"] += r["before_paid"] + r["after_paid"]
    return dict(decisions=len(records), **sums)


def negatives(exe, maps, request, data):
    # Re-sign mutations to exercise authority, not only corruption detection.
    prefix, *body, _ = request.splitlines()
    for column in (1, 2, 3, 7, 8, 9, 10):
        altered = body.copy()
        parts = altered[1].split()
        parts[column] = str(int(parts[column]) + 1).encode()
        altered[1] = b" ".join(parts)
        payload = b"\n".join(altered) + b"\n"
        run(exe, maps, prefix + b"\n" + payload + str(checksum(payload)).encode() + b"\n", negative=True)
    for bad in (request.replace(b"canal ", b"ridge ", 1), request.replace(b"25,14", b"26,14", 1),
                request.replace(b"3c729", b"4c729", 1), request + b"x", request[:-2]):
        run(exe, maps, bad, negative=True)
    lines = data.splitlines()
    for pos, col in ((0, "view"), (0, "slot"), (0, "paid"), (1, "won"), (2, "first_hit"),
                     (3, "tail_hit"), (3, "traffic2"), (3, "demand3"), (5, "value3"),
                     (6, "sequence"), (7, "won"), (7, "paid"), (-1, "value2")):
        amended = lines.copy()
        n = pos + 2 if pos >= 0 else pos
        fields = amended[n].split(b"\t")
        idx = FIELDS.index(col)
        fields[idx] = b"0" if fields[idx] != b"0" else b"1"
        amended[n] = b"\t".join(fields)
        try:
            reconcile(request, b"\n".join(amended))
        except ValueError:
            continue
        raise ValueError(f"undetected {col} modification")


def paired_archives(kit):
    default = sha(normalized(kit / "examples/dispatch/dispatch_model.hpp"))
    replacement = sha(normalized(kit / "refit/new.hpp"))
    require(default != replacement, "missing refit")
    archives = [kit / "demo", *sorted((kit / "refit/logs").iterdir())]
    require(len(archives) == 37, "expected demo and eighteen pairs")
    prior = None
    seen = set()
    for index, directory in enumerate(archives):
        meta, history, request = source(directory)
        key = tuple(meta[k] for k in ("network", "map_key", "model", "seed", "first", "left", "right"))
        require(key not in seen, "duplicate journal")
        seen.add(key)
        alt = index != 0 and index % 2 == 0
        require(meta["model"] == (replacement if alt else default), "model assignment")
        if index:
            if alt:
                require(directory.name == prior[0][:-1] + "1" and
                        all(meta[k] == prior[1][k] for k in ("network", "map_key", "seed", "first", "left",
                                                             "right", "source", "initial")), "unmatched pair")
            else:
                require(directory.name.endswith("-0"), "order")
                prior = directory.name, meta
        maps = kit / ("refit/maps.txt" if index else "examples/dispatch/networks.txt")
        yield directory, meta, history, request, alt, maps


def batch(kit, exe, refit, sink, saved=None):
    table = []
    for directory, meta, history, request, alt, maps in paired_archives(kit):
        data = normalized(saved / (directory.name + ".tsv")) if saved else run(refit if alt else exe, maps, request)
        audit = reconcile(request, data, meta, history)
        analyze(refit if alt else exe, maps, request, data, audit, sink, directory.name, saved)
        table.extend(dict(archive=directory.name, **r) for r in audit)
        if sink:
            (sink / (directory.name + ".tsv")).write_bytes(data)
    return table


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path, nargs="?")
    parser.add_argument("--inspect", type=Path, help="check existing tables only, without executing programs")
    parser.add_argument("--kit", type=Path)
    parser.add_argument("--refit", type=Path)
    parser.add_argument("--output", type=Path, help="new directory for the traces")
    args = parser.parse_args()
    if args.inspect:
        require(not (args.exe or args.refit or args.output), "inspection is read-only")
    else:
        require(args.exe and bool(args.kit) == bool(args.refit), "expected executable and optionally --kit and --refit")
    if args.output:
        args.output.mkdir(parents=True, exist_ok=False)
    if args.kit:
        result = batch(args.kit, args.exe, args.refit, args.output, args.inspect)
    else:
        maps = HERE / "networks.txt"
        request = normalized(HERE / "priority.relay")
        require(sha(request) == FIXTURE, "fixture changed")
        data = normalized(args.inspect / "demo.tsv") if args.inspect else run(args.exe, maps, request)
        result = reconcile(request, data)
        analyze(args.exe, maps, request, data, result, args.output, "demo", args.inspect)
        if not args.inspect:
            negatives(args.exe, maps, request, data)
        if args.output:
            (args.output / "demo.tsv").write_bytes(data)
    if args.output or args.inspect:
        ledger = io.StringIO()
        out = csv.DictWriter(ledger, fieldnames=list(result[0]), delimiter="\t", lineterminator="\n")
        out.writeheader()
        out.writerows(result)
        data = ledger.getvalue().encode("ascii")
        if args.output:
            (args.output / "ledger.tsv").write_bytes(data)
        else:
            require(normalized(args.inspect / "ledger.tsv") == data, "wrong ledger")
    print(json.dumps(totals(result), sort_keys=True))


if __name__ == "__main__":
    main()
