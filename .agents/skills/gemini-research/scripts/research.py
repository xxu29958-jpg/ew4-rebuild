"""Unattended Google Antigravity research. The project is never used as cwd."""
from __future__ import annotations

import argparse
import math
from pathlib import Path
import re
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parent))
from review import (MODEL, SETTINGS, Fault, canonical, digest,
                    object_line, prepare, require, validate_answer)
from windows_session import Session, classify

METRICS = ("input_tokens", "output_tokens", "thinking_tokens", "cache_read_tokens", "total_tokens")
DEFAULT_MODEL = "gemini-4-neon-xhigh"
KINDS = ("derivation", "counterexample", "design", "review")


def models(data):
    return sorted({name for line in data.decode().splitlines()
                   if MODEL.fullmatch(name := line.partition("\t")[0].strip())})


def quota(data):
    info = object_line(data)
    require(info.get("status") == "SUCCESS", "quota_unavailable")
    result = {}
    for row in info["response"].splitlines():
        columns = row.split("\t")
        if len(columns) != 4 or columns[0] != "Gemini Models":
            continue
        period = {"Weekly Limit Remaining": "weekly", "Five Hour Limit Remaining": "five_hour"}
        _, name, pct, reset = columns
        if name in period and re.fullmatch(r"\d{1,3}%", pct) and int(pct[:-1]) <= 100:
            result[period[name]] = {"remaining_percent": int(pct[:-1])}
            if re.fullmatch(r"[\dT:Z.+-]{16,32}", reset):
                result[period[name]]["reset"] = reset
    return result


def preflight(session, info, doctor):
    session.trusted_google()
    info["google_signature"] = "valid"
    version = session.call(["--version"]).decode().strip()
    require(re.fullmatch(r"\d+\.\d+\.\d+", version), "unsupported_cli")
    info.update(agy_version=version, proxy="loopback" if "HTTPS_PROXY" in session.env else "none",
                use_g1_credits=False, api_key=False)
    status = session.call(["login", "--status"])
    require(b"Signed in as " in status and b"(Google OAuth)" in status, "auth")
    info["auth"] = "Google OAuth"
    ids = models(session.call(["models"]))
    direct = [m for m in ids if "orchestrator" not in m]
    require(direct, "no_models")
    if doctor:
        info.update(models=direct, orchestrators=sorted(set(ids) - set(direct)),
                    default_model=DEFAULT_MODEL, default_available=DEFAULT_MODEL in direct)
        try:
            info["quota"] = quota(session.call(["usage", "--json"]))
        except Fault as exc:
            info["quota_error"] = str(exc)
    else:
        require(info["requested_model"] in direct, "unavailable_model")
    session.attach_lab()


def check_init(event, work, model):
    require(event.get("event") == "init" and isinstance(event.get("init"), dict), "invalid_init")
    init = event["init"]
    require(init.get("model") == model, "model_mismatch")
    require(init.get("permission_mode") == SETTINGS["toolPermission"]
            and init.get("agent") == "math-review"
            and isinstance(init.get("cwd"), str) and Path(init["cwd"]) == work
            and not init.get("json_schema"), "policy_mismatch")
    require(isinstance(init.get("tools"), list) and any(t in init["tools"] for t in ("call_mcp_tool", "mcp_mathlab_compute")), "no_lab")
    require(isinstance(event.get("conversation_id"), str) and event["conversation_id"], "invalid_init")
    return event["conversation_id"]


def final_result(result, info):
    require(isinstance(result, dict), "invalid_stream")
    if result.get("status") != "SUCCESS":
        raise Fault(classify(str(result.get("error", "")).encode()))
    usage = result.get("usage")
    info["usage"] = {k: usage[k] for k in METRICS if isinstance(usage, dict)
                     and type(usage.get(k)) is int and usage[k] >= 0}
    seconds = result.get("duration_seconds")
    if type(seconds) in (int, float) and math.isfinite(seconds) and seconds >= 0:
        info["cli_seconds"] = seconds
    info["turns"] = result.get("num_turns") if type(result.get("num_turns")) is int else None
    require(info["turns"] == 1, "unexpected_turns")
    require(not info.get("agent_error"), "agent_error")
    response = result.get("response")
    require(isinstance(response, str), "invalid_answer")
    return validate_answer(object_line(response))


def stream(proc, work, packet, info):
    # Wait for the effective configuration before disclosing any task bytes.
    first = proc.stdout.readline(65537)
    require(first, "no_result")
    require(len(first) <= 65536, "invalid_init")
    initial = object_line(first)
    run_id = check_init(initial, work, packet["model"])
    info.update(model=initial["init"]["model"], permission=initial["init"]["permission_mode"],
                lab_steps=0, host_steps=0)
    body = {"event": "user", "message": {"content": canonical(packet["question"])}}
    info["disclosed"] = True  # A failed write can still have sent a prefix.
    proc.stdin.write((canonical(body) + "\n").encode())
    proc.stdin.close()
    result = None
    size = 0
    seen = set()
    for _ in range(8192):
        line = proc.stdout.readline(512 * 1024 + 1)
        if not line:
            break
        size += len(line)
        require(len(line) <= 512 * 1024 and size <= 4 * 1024 * 1024, "oversize_output")
        event = object_line(line)
        require(result is None and event.get("conversation_id", run_id) == run_id, "invalid_stream")
        typ = event.get("event")
        part = event.get(typ)
        require(isinstance(part, dict) and part.get("conversation_id", run_id) == run_id, "invalid_stream")
        if typ == "result":
            result = final_result(part, info)
            continue
        require(typ == "step_update" and not part.get("subagent_info"), "unexpected_event")
        step = part.get("step_type")
        if step == "error_message":
            info["agent_error"] = True
            continue
        if step == "tool" or part.get("tool_info") or part.get("tool_name"):
            tool = part.get("tool_info") or {}
            name = part.get("tool_name") or tool.get("name")
            if name != "mcp_mathlab_compute" or tool.get("name", name) != name:
                info["host_steps"] += 1
                raise Fault("unexpected_tool")
            if name == "mcp_mathlab_compute" and part.get("step_index") not in seen:
                seen.add(part.get("step_index"))
                info["lab_steps"] += 1
        else:
            require(step in ("user_input", "agent_response", "checkpoint"), "unexpected_event")
    else:
        raise Fault("oversize_output")
    require(result, "no_result")
    return result


def research(session, packet, info):
    args = ["--input-format", "stream-json", "--output-format", "stream-json",
            "--model", packet["model"], "--mode", SETTINGS["agentMode"], "--agent", "math-review",
            "--disable-slash-commands", "--sandbox", "--settings", canonical(SETTINGS),
            "--print-timeout", f"{max(1,int(session.remaining()))}s"]
    t0 = time.monotonic()
    answer = session.call(args, reader=lambda p: stream(p, session.work, packet, info),
                          cap=session.remaining())
    info["process_seconds"] = round(time.monotonic() - t0, 3)
    require(all(p.name == "notebook.json" and p.is_file() and not p.is_symlink()
                for p in session.work.iterdir()), "unexpected_file")
    info["notebook"] = (session.work / "notebook.json").exists()
    return answer


class Parser(argparse.ArgumentParser):
    def error(self, message):
        raise Fault("arguments")


def arguments(argv):
    p = Parser(allow_abbrev=False, description=__doc__)
    cmds = p.add_subparsers(dest="action", required=True)
    for command in ("doctor", "preview", "run"):
        sub = cmds.add_parser(command, allow_abbrev=False)
        if command != "preview":
            sub.add_argument("--timeout", type=int, default=1800, help="Total seconds including startup")
        if command == "doctor":
            continue
        sub.add_argument("--model", default=DEFAULT_MODEL,
                         help=f"Direct model ID (default {DEFAULT_MODEL}, no automatic fallback)")
        sub.add_argument("--kind", required=True, choices=KINDS)
        group = sub.add_mutually_exclusive_group(required=True)
        group.add_argument("--task")
        group.add_argument("--task-file")
        sub.add_argument("--context", action="append", default=[])
        if command == "run":
            sub.add_argument("--reviewed", required=True, help="Local digest from preview")
    return p.parse_args(argv)


def execute(argv):
    started = time.monotonic()
    info = {"ok": False, "disclosed": False}
    session = None
    try:
        args = arguments(argv)
        info["action"] = args.action
        if args.action != "doctor":
            packet, seal = prepare(args)
            info.update(request_sha256=seal, requested_model=args.model, kind=args.kind)
            if args.action == "preview":
                return info | {"ok": True, "preview": packet}
            require(args.reviewed == seal, "review_changed")
        require(1 <= args.timeout <= 7200, "invalid_timeout")
        session = Session(args.timeout)
        info["run"] = session.path.name
        preflight(session, info, args.action == "doctor")
        if args.action == "run":
            answer = research(session, packet, info)
            info.update(answer=answer, answer_sha256=digest(canonical(answer).encode()))
        info["ok"] = True
    except Fault as exc:
        info["error"] = str(exc)
    except (OSError, UnicodeError):
        info["error"] = "local_io"
    except Exception:
        info["error"] = "unexpected_failure"
    if session is not None:
        info["profile_removed"] = session.dispose_profile()
    info["elapsed_seconds"] = round(time.monotonic() - started, 3)
    if session is not None:
        try:
            with (session.path / "receipt.json").open("x", encoding="utf-8") as f:
                f.write(canonical(info) + "\n")
        except OSError:
            info.update(ok=False, error="receipt_failed")
    return info


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    reply = execute(sys.argv[1:])
    print(canonical(reply))
    sys.exit(0 if reply["ok"] else 1)
