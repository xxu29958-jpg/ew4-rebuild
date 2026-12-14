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
from strategy_lab import artifacts, competition, replay  # noqa: E402
from ledger import LIMIT, PANEL_COLUMNS, require, schedule, totals  # noqa: E402

NETWORKS = HERE / "networks.txt"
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


def geography(network, networks=NETWORKS):
    for block in networks.read_text(encoding="utf8").strip().split("\n\n"):
        first, top, bottom, *rows = block.splitlines()
        _, name, lhs, rhs, count = first.split()
        if name == network:
            numbers = list(map(int, (top + " " + bottom).split()))
            points = list(zip(numbers[::2], numbers[1::2]))
            links = [list(map(int, row.split())) for row in rows]
            require(len(points) == 10 and len(links) == int(count), "geography")
            return dict(points=points, links=links, depots=[int(lhs), int(rhs)])
    raise ValueError("unknown network")


def normalized_sha(path):
    return hashlib.sha256(path.read_bytes().replace(b"\r\n", b"\n")).hexdigest()


def source_sha():
    files = [*HERE.glob("*.cpp"), *HERE.glob("*.hpp"),
             *(ROOT / "src/algorithms").glob("*.hpp"), *(ROOT / "src/search").glob("*.hpp")]
    rows = sorted((p.relative_to(ROOT).as_posix(), p) for p in files
                  if not p.name.endswith(("_test.cpp", "dispatch_model.hpp", "sample.cpp", "predict.cpp")))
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


def inspect(folder, summary, *, suffixes=None):
    """Independently reconcile the observer's evidence without reimplementing the rules."""
    logs = {stem: replay.read_tsv(folder / (stem + ".tsv"))
            for stem in ("actions", "roots", "charges", "jobs", "receipts", "routes")}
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
    receipts, paid = {}, set()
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
        require(len(subset("jobs")) == 5, "missing offers")
        require(cash == [int(a["cash0_before"]), int(a["cash1_before"])], "starting cash")
        cash[side] -= int(a["bill"])
        require(cash[side] >= 0, "unfunded reservation")
        terms = {int(x["id"]): x for x in subset("jobs")}
        for van, job in enumerate(map(int, a["loads"].split(","))):
            if job < 0:
                continue
            key = side, van, job
            require(job in terms and key not in receipts, "invalid commitment")
            receipts[key] = terms[job]
        require(len(subset("receipts")) == int(a["received"]), "arrival count")
        for event in subset("receipts"):
            s, van, job = (int(event[k]) for k in ("side", "van", "job"))
            original = receipts.pop((s, van, job))
            require((original["fare"], original["destination"], original["due"]) ==
                    (event["fare"], event["to"], event["due"]), "unmatched invoice")
            require(int(event["start"]) <= int(event["day"]) <= summary["day"], "settlement date")
            if int(event["revenue"]):
                require(event["revenue"] == event["fare"] and job not in paid and event["outcome"] == "0",
                        "duplicate or inconsistent payment")
                paid.add(job)
            cash[s] += int(event["revenue"])
        if i % 2 and i < 15:
            cash = [v + 6 for v in cash]
        require(cash == [int(a["cash0_after"]), int(a["cash1_after"])], "cash transition")
    require(not receipts and before == str(summary["final"]), "pending dispatches or end mismatch")
    require(len(paid) == summary["left_served"] + summary["right_served"], "unverified delivery")
    require(sum(int(a["bill"]) for a in actions) == sum(int(t["cost"]) for t in logs["receipts"]), "trip charges")
    if suffixes is not None:
        require(not suffixes, "use an empty suffix map per match")
        suffixes.update(fresh)
    return logs, budgets
