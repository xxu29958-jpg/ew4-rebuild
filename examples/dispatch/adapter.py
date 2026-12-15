"""Relay's experiment and trace adapter. Keep policy and network names here."""
from __future__ import annotations

from dataclasses import dataclass
import csv
import hashlib
import io
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from strategy_lab import artifacts, batches, competition, replay  # noqa: E402
from ledger import LIMIT, PANEL_COLUMNS, fields, require, schedule, totals  # noqa: E402
from transit import NETWORKS, RECEIPTS, ROUTES, geography, reconcile  # noqa: E402

DEFAULT = (25, 14, 9, 65, 1, 1)
FIXED = (*DEFAULT[:4], 0, 1)


def profile(p):
    return ",".join(map(str, p))


@dataclass(frozen=True, order=True)
class Request:
    network: str
    seed: int
    first: int
    left: tuple[int, ...] = DEFAULT
    right: tuple[int, ...] = FIXED

    def line(self):
        return f"{self.network} {self.seed} {self.first} {profile(self.left)} {profile(self.right)}"


def normalized_sha(path):
    return hashlib.sha256(path.read_bytes().replace(b"\r\n", b"\n")).hexdigest()


def source_sha():
    files = [*HERE.glob("*.cpp"), *HERE.glob("*.hpp"),
             *(ROOT / "src/algorithms").glob("*.hpp"), *(ROOT / "src/search").glob("*.hpp")]
    rows = sorted((p.relative_to(ROOT).as_posix(), p) for p in files
                  if not p.name.endswith(("_test.cpp", "dispatch_model.hpp", "sample.cpp", "predict.cpp", "timetable.cpp")))
    key = "relay-build-v1" + "".join(f"|{name}={normalized_sha(path)}" for name, path in rows)
    return hashlib.sha256(key.encode()).hexdigest()


def identity(exe, model=HERE / "dispatch_model.hpp"):
    return dict(rules="relay.1", source=source_sha(), model=normalized_sha(model),
                exe=artifacts.file_sha256(exe), network=normalized_sha(NETWORKS), budget=LIMIT)


def run(exe, requests, *, audit=None, resume=None):
    require(requests and len(set(requests)) == len(requests), "empty or duplicated matches")
    command = [Path(exe).resolve(), "audit" if audit else "batch", NETWORKS]
    if audit:
        require(len(requests) == 1, "one match per audit")
        command.append(audit)
    if resume:
        require(audit, "resume needs an audit directory")
        command.append(resume)
    buf = "".join(r.line() + "\n" for r in requests).encode("ascii")
    res = subprocess.run(command, input=buf, capture_output=True, timeout=max(30, len(requests)))
    if res.returncode:
        raise RuntimeError(f"relay failed ({res.returncode}): {res.stderr.decode('utf8', 'replace')[:300]}")
    return res.stdout.replace(b"\r\n", b"\n")


def decode(data, requests, build, offset=0):
    table = csv.DictReader(io.StringIO(data.decode("ascii")), delimiter="\t", strict=True)
    require(table.fieldnames and len(table.fieldnames) == len(set(table.fieldnames)), "ambiguous columns")
    result = []
    for raw, r in zip(table, requests, strict=True):
        require(None not in raw and None not in raw.values(), "ragged summary")
        require(all(raw[k] == build[k] for k in ("rules", "source", "model")), "wrong executable inputs")
        d = {k: v if k in ("rules", "source", "model", "network", "left", "right") else int(v)
             for k, v in raw.items()}
        require((d["network"], d["seed"], d["first"], d["left"], d["right"]) ==
                (r.network, r.seed, r.first, profile(r.left), profile(r.right)), "unmatched request")
        require(d["start"] == offset and d["steps"] == 16 - offset and d["day"] >= 8, "incomplete schedule")
        require(d["steps"] == d["single"] + d["tree"] + d["staged"], "unresolved decision")
        require(1 <= d["high"] <= LIMIT and d["steps"] <= d["nodes"] <= d["steps"] * d["high"], "budget")
        require(0 <= d["selected"] <= d["extra"] <= d["steps"], "regional award")
        require(d["receipts"] == d["left_sent"] + d["right_sent"], "unfinished trips")
        for side in ("left_", "right_"):
            sent, served, late, beaten, cost, revenue, profit, cash = (
                d[side+k] for k in ("sent", "served", "late", "beaten", "cost", "revenue", "profit", "cash"))
            require(min(sent, served, late, beaten, cost, revenue, cash) >= 0, "negative accounts")
            require(sent == served + beaten + late and sent <= 3 * 8, "trip count")
            require(profit == revenue - cost and cash == 43 + 7 * 6 + profit, "cash ledger")
        result.append(d)
    return result


def opportunity(a, roots, summary, preceding):
    peer = summary["right" if int(a["side"]) == 0 else "left"]
    actor = summary["left" if int(a["side"]) == 0 else "right"]
    case = (summary["rules"], summary["source"], summary["model"], summary["map_key"], summary["seed"],
            summary["first"], peer, actor.rsplit(",", 1)[0], a["before"], a["view"], a["turn"], a["side"],
            None if preceding is None else (preceding["traffic"], preceding["demand"]))
    entries = tuple(competition.Entry(o["loads"], int(o["stage"]), int(o["visits"]), int(o["nodes"]),
                                      o["won"] == "1", o["extra"] == "1") for o in roots)
    return competition.Decision(case, LIMIT, tuple(int(a[k]) for k in ("screen", "contender", "final")),
                                int(a["finalists"]), int(a["draws"]), entries)


def check_evidence(decision, roots, trials, groups, staged):
    """Replay risk inputs using the portable ledger alongside Relay's price checks."""
    samples = {}
    if staged:
        def convert(row):
            phase, i, draw, before, after, limit, cached, value = fields(
                row, "phase offer draw before after limit cached value")
            require(0 <= i < len(roots) and row["complete"] in ("0", "1"), "unknown or invalid trial")
            return batches.Charge(phase, roots[i]["loads"], draw, before, after, limit, cached, value,
                                  row["complete"] == "1")

        marks = []
        for g in groups:
            require(g["complete"] in ("0", "1"), "invalid panel")
            marks.append(batches.Batch(*fields(g, "phase draw size"), g["complete"] == "1"))
        evidence = batches.ledger(decision, map(convert, trials), marks)
        samples = evidence.values
    else:
        for row in trials:
            if row["phase"] == ("2" if len(roots) > 1 else "0") and row["complete"] == "1":
                load = roots[int(row["offer"])]["loads"]
                samples.setdefault(load, []).append(int(row["value"]))
    for root in roots:
        v = samples.get(root["loads"], ())
        require(len(v) == int(root["effective"]), "mismatched risk support")
        if v:
            require(batches.integer_risk(v) == fields(root, "expected tail"), "mismatched risk values")


def inspect(folder, summary, *, suffixes=None, networks=NETWORKS):
    """Reconcile recorded decisions, public commitments and accounts without resimulation."""
    logs = {stem: replay.read_tsv(folder / (stem + ".tsv"))
            for stem in ("actions", "roots", "charges", "jobs")}
    logs["receipts"] = replay.read_tsv(folder / "receipts.tsv", schema=RECEIPTS, allow_empty=True)
    logs["routes"] = replay.read_tsv(folder / "routes.tsv", schema=ROUTES, allow_empty=True)
    logs["panels"] = replay.read_tsv(folder / "panels.tsv", schema=PANEL_COLUMNS, allow_empty=True)
    actions = logs["actions"]
    require(summary["start"] == 0 and len(actions) == 16, "incomplete audit")
    require(sum(int(a["nodes"]) for a in actions) == summary["nodes"], "decision totals")
    totals(actions, summary)
    for stream in logs.values():
        turns = [int(r["turn"]) for r in stream]
        require(turns == sorted(turns) and all(0 <= i < len(actions) and r["turn"] == str(i)
                                              for i, r in zip(turns, stream)), "unexpected audit turn")
    fresh = {}
    require(summary["first"] in (0, 1), "missing initiative")
    before = str(summary["initial"])
    budgets = []
    cash = [43, 43]
    for i, a in enumerate(actions):
        side = int(a["side"])
        require(side == (summary["first"] ^ (i % 2)) and int(a["day"]) == i//2, "wrong dispatch authority")
        require(int(a["turn"]) == i and a["before"] == before, "broken transition sequence")
        before = a["after"]
        def subset(k):
            return [r for r in logs[k] if r["turn"] == str(i)]
        roots = subset("roots")
        ledger = opportunity(a, roots, summary, actions[i-1] if i else None)
        budgets.append(ledger)
        trials = subset("charges")
        prefix = schedule(a, roots, trials, subset("panels"), summary)
        if prefix is not None:
            fresh[i] = prefix
        winner = roots[int(a["winner"])]
        require(ledger.winner.key == a["loads"] == winner["loads"] and winner["cost"] == a["bill"], "commitment")
        require(sum(ledger.spent) == int(a["nodes"]) and all(o["feasible"] == "1" for o in roots), "node budget")
        costs = [0] * len(roots)
        cursor = 0
        for j, trial in enumerate(trials):
            require(int(trial["step"]) == j and cursor == int(trial["before"]), "cursor gap")
            end = int(trial["after"])
            require(cursor <= end <= int(trial["limit"]) <= LIMIT, "overspend")
            slot = int(trial["offer"])
            require(0 <= slot < len(costs), "unknown offer")
            costs[slot] += end - cursor
            cursor = end
        require(cursor == int(a["nodes"]) and costs == [e.cost for e in ledger.entries], "trial costs")
        check_evidence(ledger, roots, trials, subset("panels"), prefix is not None)
        require(len(subset("jobs")) == 5, "missing offers")
        require(cash == [int(a["cash0_before"]), int(a["cash1_before"])], "starting cash")
        cash[side] -= int(a["bill"])
        require(cash[side] >= 0, "unfunded reservation")
        require(len(subset("receipts")) == int(a["received"]), "arrival count")
        for event in subset("receipts"):
            s = int(event["side"])
            require(s in (0, 1), "invalid receipt side")
            cash[s] += int(event["revenue"])
        if i % 2 and i < 15:
            cash = [v + 6 for v in cash]
        require(cash == [int(a["cash0_after"]), int(a["cash1_after"])], "cash transition")
    require(before == str(summary["final"]), "end mismatch")
    reconcile(logs, summary, networks)
    if suffixes is not None:
        require(not suffixes, "use an empty suffix map per match")
        suffixes.update(fresh)
    return logs, budgets
