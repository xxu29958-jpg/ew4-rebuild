"""Local append-only snapshots for independent mathematical proposals. No calls."""
from __future__ import annotations

import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from review import ROOT, Fault, canonical, check_path, check_root, digest, object_line, require, validate_answer

STAGES = ("independent", "received", "reviewed", "judged")


def snapshot(path, limit=256 * 1024):
    info = check_path(path, file=True)
    require(0 < info.st_size <= limit, "invalid_size")
    raw = path.read_bytes()
    require(len(raw) == info.st_size, "input_changed")
    return raw


def bind_preview(path):
    record = object_line(snapshot(path))
    require(record.get("action") == "preview" and record.get("ok") is True, "invalid_preview")
    packet = record["preview"]
    require(digest(canonical(packet).encode()) == record["request_sha256"]
            and record["kind"] == packet["question"]["role"], "changed_preview")
    return record


def receipt(run, want):
    require(re.fullmatch(r"[a-f0-9]{32}", run), "invalid_run")
    data = object_line(snapshot(ROOT / "runs" / run / "receipt.json"))
    require(data["run"] == run and data.get("ok") is True and data.get("action") == "run"
            and data.get("disclosed") is True and data["kind"] == want["kind"]
            and data["request_sha256"] == want["request_sha256"]
            and data["model"] == want["preview"]["model"], "unmatched_receipt")
    answer = validate_answer(data["answer"])
    require(digest(canonical(answer).encode()) == data.get("answer_sha256"), "changed_receipt")
    return data


def archive(args):
    require(re.fullmatch(r"[a-z][a-z0-9-]{1,47}", args.case), "invalid_case")
    check_root()
    root = ROOT / "pairs"
    check_path(ROOT)
    if args.stage == "independent":
        root.mkdir(exist_ok=True)
    check_path(root)
    dest = root / args.case
    if args.stage != "independent":
        check_path(dest)
    previous = None
    history = []
    stages = STAGES if args.stage == "verify" else STAGES[:STAGES.index(args.stage)]
    for stage in stages:
        node = object_line(snapshot(dest / (stage + ".json"), 1024 * 1024))
        require(node["case"] == args.case and node["stage"] == stage
                and node["previous"] == previous, "chain_mismatch")
        previous = digest(canonical(node).encode())
        history.append(node)
    if args.stage == "verify":
        # Keep an independent copy of the head digest outside this case folder.
        require(previous == args.expected, "seal_mismatch")
        require(digest(snapshot(args.holdout)) == history[0]["holdout_commitment"], "holdout_changed")
        for index, key in ((1, "problem"), (2, "exchange")):
            stored = history[index]["gemini"]
            current = receipt(stored["run"], history[index][key])
            require(canonical(current) == canonical(stored), "changed_receipt")
        return previous
    node = {"case": args.case, "stage": args.stage, "previous": previous,
            "utc": datetime.now(timezone.utc).isoformat()}
    if args.stage == "independent":
        require(args.budget > 0, "invalid_budget")
        node.update(problem=bind_preview(args.preview), codex=snapshot(args.codex).decode("utf-8-sig"),
                    budget=args.budget, holdout_commitment=digest(snapshot(args.holdout)))
    elif args.stage == "received":
        problem = history[0]["problem"]
        if args.preview:
            retry = bind_preview(args.preview)
            require(retry["preview"]["question"] == problem["preview"]["question"], "problem_changed")
            problem = retry
        node.update(problem=problem, gemini=receipt(args.run, problem))
    elif args.stage == "reviewed":
        critique = bind_preview(args.preview)
        require(critique["kind"] == "review", "not_review")
        node.update(codex=snapshot(args.codex).decode("utf-8-sig"), exchange=critique,
                    gemini=receipt(args.run, critique))
    else:
        require(digest(snapshot(args.holdout)) == history[0]["holdout_commitment"], "holdout_changed")
        node.update(decision=args.decision, budget=history[0]["budget"],
                    evaluation=snapshot(args.evaluation).decode("utf-8-sig"),
                    games=snapshot(args.games).decode("utf-8-sig"))
    data = canonical(node)
    require(len(data.encode()) < 1024 * 1024, "oversize_archive")
    if args.stage == "independent":
        require(not dest.exists(), "already_exists")
        dest.mkdir()
        check_path(dest)
    with (dest / (args.stage + ".json")).open("x", encoding="utf-8", newline="\n") as f:
        f.write(data + "\n")
    return digest(data.encode())


def arguments(argv):
    p = argparse.ArgumentParser(description=__doc__)
    commands = p.add_subparsers(dest="stage", required=True)
    for name in (*STAGES, "verify"):
        q = commands.add_parser(name)
        q.add_argument("--case", required=True)
        if name in ("independent", "reviewed"):
            q.add_argument("--codex", type=Path, required=True)
        if name in ("received", "reviewed"):
            q.add_argument("--run", required=True)
        if name == "verify":
            q.add_argument("--expected", required=True, help="Archived head digest from judged")
        if name not in ("judged", "verify"):
            q.add_argument("--preview", type=Path, required=name != "received")
        if name in ("independent", "judged", "verify"):
            q.add_argument("--holdout", type=Path, required=True, help="Private seed or split manifest")
        if name == "independent":
            q.add_argument("--budget", type=int, required=True)
        if name == "judged":
            q.add_argument("--evaluation", type=Path, required=True)
            q.add_argument("--games", type=Path, required=True)
            q.add_argument("--decision", required=True,
                           choices=("neither", "codex", "gemini", "combine", "insufficient"))
    return p.parse_args(argv)


if __name__ == "__main__":
    try:
        print(json.dumps({"ok": True, "sha256": archive(arguments(sys.argv[1:]))}))
    except (Fault, OSError, UnicodeError, ValueError, KeyError, TypeError) as exc:
        print(json.dumps({"ok": False, "error": str(exc) if isinstance(exc, Fault) else "local_archive"}))
        sys.exit(1)
