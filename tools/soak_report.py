"""Offline audit of one 1805 natural-run timeline. Never launch commands found in logs."""
import csv
import hashlib
import json
import re
from collections import Counter, defaultdict
from pathlib import Path

from world_endgame import endgame_report, experience_metrics
from endgame_core.combat_and_endgame import _decode_ew4save_summary

DAY = 86400
SCENARIO = "world1805-theater.btl"
ENTRY_COLUMNS = "step round seat phase sector city source landing role vanguard reserve unit".split()


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def verify_activation(raw, build, observer, clients):
    """The release on the actual client receipt must agree with the manifest."""
    if hashlib.sha256(raw).hexdigest() != clients["activation"]:
        raise ValueError("activation receipt checksum mismatch")
    receipt = json.loads(raw.decode("utf-8-sig"))
    if not isinstance(receipt, dict) or receipt.get("release") != "final":
        raise ValueError("activation receipt must confirm the final release")
    if len({observer, clients["windows"], clients["android"]}) != 3:
        raise ValueError("observer, Windows client and APK must be distinct")
    if (receipt.get("native_head") != build or receipt.get("candidate_1805") is not True
            or receipt.get("enhanced_theater_operators") != "11"
            or receipt.get("apk_sha256") != clients["android"]
            or receipt.get("exe_sha256") != clients["windows"]
            or receipt.get("observer_sha256") != observer):
        raise ValueError("activation receipt does not match the three programs")


def rows(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        yield from csv.DictReader(stream, delimiter="\t")


def schedule(index):
    # Preserve the existing natural/v2 seed series across revisions.
    key = f"1805/Candidate/7cdcd2c/natural/v2/{index}".encode()
    seat, seed = (index + 2) % 3, int(hashlib.sha256(key).hexdigest()[:8], 16)
    return f"g{index:04d}-{seat}-{seed}", seat, seed


def entry_log(folder):
    """Only a candidate observe process publishes this before its first round."""
    path = folder / "guarded-entries.tsv"
    with path.open(encoding="utf-8-sig") as stream:
        if stream.readline(256) != "\t".join(ENTRY_COLUMNS) + "\n":
            raise ValueError("guarded entry header mismatch")
    return path


def guarded_entries(folder, expected):
    """Only the queued computer path records these. Old command logs are ambiguous."""
    if expected is None:
        return None
    path = entry_log(folder)
    if digest(path) != expected:
        raise ValueError("guarded entry checksum mismatch")
    pending = None
    previous = 0
    receipts = {}
    with path.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream, delimiter="\t")
        for row in reader:
            if None in row or None in row.values():
                raise ValueError("incomplete guarded entry")
            values = {k: int(v) for k, v in row.items() if k not in ("role", "phase")}
            step, unit, reserve = values["step"], values["unit"], values["reserve"]
            key = {k: v for k, v in values.items() if k not in ("step", "unit")}
            role = "capture" if values["landing"] == values["city"] else "screen"
            if (step <= previous or reserve <= 0 or values["vanguard"] in (0, reserve)
                    or row["role"] != role):
                raise ValueError("invalid guarded entry identity")
            previous = step
            if row["phase"] == "submitted":
                if pending or unit != reserve:
                    raise ValueError("invalid guarded submission")
                pending = (step, key)
                continue
            if (not pending or pending[1] != key or row["phase"] not in ("applied", "rejected")
                    or (row["phase"] == "rejected" and unit)):
                raise ValueError("unmatched guarded settlement")
            receipts[step] = dict(**key, submitted=pending[0], settled=step, phase=row["phase"],
                                  role=role, unit=unit, arrived=row["phase"] == "applied" and unit == reserve)
            pending = None
    if pending:
        raise ValueError("missing guarded settlement")
    return receipts


def review_window(folder, last, entry_sha256=None):
    # The terminal settlement can repeat the last round number. Count one
    # opening, but reconcile both transitions before collapsing rows.
    openings = {}
    previous = {}
    balances = dict(checked=0, mismatches=0, examples=[])
    for row in rows(folder / "rounds.tsv"):
        seat, units = int(row["seat"]), int(row["units"])
        if seat in previous:
            created, removed = int(row["units_created"]), int(row["units_removed"])
            balances["checked"] += 1
            if previous[seat] + created - removed != units:
                balances["mismatches"] += 1
                if len(balances["examples"]) < 8:
                    balances["examples"].append(dict(round=int(row["round"]), seat=seat,
                        previous=previous[seat], created=created, removed=removed, current=units))
        previous[seat] = units
        openings.setdefault((int(row["round"]), row["country"]), row)
    stats = defaultdict(Counter)
    waiting = {}
    for (turn, name), row in openings.items():
        active = row["defeated"] == "0"
        info = stats[name]
        if active:
            info["active_openings"] += 1
            for key in ("food", "industry", "gold"):
                info[key + "_zero"] += int(row[key] == "0")
        if active and int(row["cities"]) and not int(row["units"]):
            start = waiting.setdefault(name, turn)
            if turn - start + 1 > info["without_units"]:
                info["without_units"] = turn - start + 1
                info["from_round"], info["to_round"] = start, turn
        elif waiting.pop(name, None) is not None and active and int(row["units"]):
            info["rebuilt_after_gap"] += 1
    attacks = Counter()
    entries = guarded_entries(folder, entry_sha256)
    verified = []
    for row in rows(folder / "commands.tsv"):
        if entries and (entry := entries.pop(int(row["step"]), None)):
            if row["kind"] != "1" or any(int(row[k]) != entry[dest] for k, dest in
                    (("round", "round"), ("seat", "seat"), ("source", "source"), ("target", "landing"))):
                raise ValueError("guarded settlement disagrees with command")
            verified.append(entry)
        if int(row["round"]) > last - 50 and row["kind"] in {"3", "10", "attack", "steady_attack"}:
            attacks[row["seat"]] += 1
    if entries:
        raise ValueError("missing guarded command")
    frames = [dict(round=r, country=c, **{k: int(row[k]) for k in
              ("cities", "units", "strength", "gold", "industry", "food")})
              for (r, c), row in openings.items() if r in (40, 120, last)]
    return dict(economy=stats, openings=frames, last_50_attack_commands_by_seat=attacks, unit_balance=balances,
                guarded_entries=verified if entry_sha256 is not None else None)


def verify_opening(folder, seat):
    """Use the same independent save reader during play and offline review."""
    save = _decode_ew4save_summary(folder / "initial.ew4save")
    if not save:
        raise ValueError("initial save decoder failure")
    if save["human_seat"] != seat or save["player_won"] is not None:
        raise ValueError("unexpected player or completed opening")
    return save["ver"]


def verify_saves(folder, seat, event):
    """Cheap check before spending CPU on another game. No ledger scans."""
    result = event["result"]
    if type(result.get("player_won")) is not bool:
        raise ValueError("missing terminal outcome")
    verify_opening(folder, seat)
    if digest(folder / "initial.ew4save") != event["initial_sha256"]:
        raise ValueError("initial save digest mismatch")
    path = folder / "final.ew4save"
    save = _decode_ew4save_summary(path)
    if not save or digest(path) != event["terminal_sha256"]:
        raise ValueError("terminal save digest or decoder failure")
    if (save["human_seat"] != seat or save["player_won"] is not result["player_won"]
            or save["round"] != result["round"]):
        raise ValueError("terminal save and observer disagree")


def evaluate(folder, seat, seed, event):
    if folder.resolve().parent != folder.parent.resolve():
        raise ValueError("unexpected game path")
    verify_saves(folder, seat, event)
    exp = next(rows(folder / "experiment.tsv"))
    if [exp[k] for k in ("scenario", "seat", "seed", "player_policy", "enemy_policy", "steady",
                         "domination", "tuning")] != [SCENARIO, str(seat), str(seed), "enhanced",
                                                       "enhanced", "1", "1", "standard"]:
        raise ValueError("experiment identity mismatch")
    summary = endgame_report(folder, window=50)
    metrics = experience_metrics(folder, seat)
    result = event["result"]
    if (metrics["conflict_reasons"] or summary["campaign_ended"] is not True
            or summary["winner_witness"] != "final.ew4save"
            or summary["player_won"] is not result["player_won"]
            or summary["observed_steps"] != result["steps"]
            or summary["final_snapshot_round"] != result["round"]):
        raise ValueError("result, save or telemetry did not agree on termination")
    keys = ("seat", "seat_units_created", "seat_units_removed", "first_effective_contact_round",
            "directive_rounds", "reserve_assignment_rounds", "support_grant_rounds",
            "planning_p95_us_max", "settle_p95_us_median", "round_elapsed_ms_p95")
    return dict(name=folder.name, **summary, **{k: metrics[k] for k in keys},
                **review_window(folder, summary["last_played_round"], event.get("entry_sha256")))


def audit(root):
    root = Path(root).resolve()
    events = []
    errors = []
    with (root / "timeline.jsonl").open(encoding="utf-8-sig") as stream:
        for line in stream:
            try:
                events.append(json.loads(line))
            except json.JSONDecodeError:
                errors.append("torn timeline")
                break
    if not events or events[0].get("event") != "begin":
        raise ValueError("missing begin record")
    begin = events[0]
    exe = root / "ew4-playthrough.exe"
    if not exe.is_file() or digest(exe) != begin.get("sha256"):
        errors.append("executable mismatch")
    current = None
    games = []
    started = peak = 0
    wall = awake = 0
    stop = "missing finished"
    tail = None
    for i, event in enumerate(events):
        t, u = event["wall_s"], event["awake_s"]
        if not (wall <= t <= wall + 90 and awake <= u and abs(t - u) <= 20):
            errors.append("interrupted clock or heartbeat")
        wall, awake = t, u
        kind = event["event"]
        if kind == "begin" and i == 0:
            continue
        if kind == "game_start" and not current and not tail:
            current = schedule(started)
            if begin.get("release") == "final" and tuple(event.get(k) for k in ("name", "seat", "seed")) != current:
                errors.append("unexpected seat or seed")
            started += 1
        elif kind == "sample" and current:
            peak = max(peak, event["peak"])
        elif kind == "game_end" and current:
            name, seat, seed = current
            # Retain any independently verifiable outcome in an older archive.
            # Only the final qualification requires the candidate log.
            if begin.get("release") == "final" and not event.get("entry_sha256"):
                errors.append(f"{name} missing candidate observer evidence")
            try:
                games.append(evaluate(root / name, seat, seed, event))
            except (ValueError, KeyError, OSError, StopIteration) as exc:
                errors.append(f"{name} {exc}")
            current = None
        elif kind == "deadline_current_game_incomplete" and current and wall >= DAY:
            tail = current[0]
            current = None
        elif kind == "finished" and i == len(events) - 1:
            stop = event["reason"]
        else:
            errors.append(kind)
    if current:
        tail = current[0]
    duration_ok = (stop == "deadline" and DAY <= wall <= DAY + 90 and awake >= DAY - 1
                   and not errors and started > 0 and (not current))
    clients = begin.get("client_hashes", {})
    frozen = (begin.get("release") == "final" and begin.get("operators") == "11"
              and bool(re.fullmatch("[a-f0-9]{40}", begin.get("build", "")))
              and all(re.fullmatch("[a-f0-9]{64}", value) for value in
                      [begin.get("manifest_sha256", "")] + [clients.get(k, "") for k in ("windows", "android", "activation")]))
    if frozen:
        try:
            verify_activation((root / "activation.json").read_bytes(), begin["build"], begin.get("sha256"), clients)
        except OSError:
            errors.append("activation receipt unavailable")
            frozen = False
        except ValueError as exc:
            errors.append(str(exc))
            frozen = False
    return dict(build=begin.get("build"), frozen=frozen, wall_s=wall, awake_s=awake,
                stop=stop, errors=sorted(set(errors)), duration_ok=duration_ok,
                final_run_verified=bool(duration_ok and frozen and games),
                peak_sample_mib=round(peak / 2**20, 2), unfinished_game=tail, games=games)


def report(root, output):
    data = audit(root)
    lines = ["# 1805 自然运行", "", f"版本 {data['build']}，停止原因 {data['stop']}。",
             f"墙钟 {data['wall_s']} 秒，清醒 {data['awake_s']} 秒，采样峰值 {data['peak_sample_mib']} MiB。",
             f"最终版连续运行核验 {'通过' if data['final_run_verified'] else '未通过'}，"
             f"已核实终局 {len(data['games'])} 局。未完成局 {data['unfinished_game'] or '无'}。",
             "运行核验只描述时长和记录完整性。兵力、行动和城池变化供复盘，不判定玩法合格。"]
    lines.extend("- " + error for error in data["errors"])
    for game in data["games"]:
        lines += ["", f"## {game['name']}", "",
                  f"R{game['final_snapshot_round']}，{game['victory_condition']}，存活 {game['surviving_countries']} 国，"
                  f"证据 {game['winner_witness']}。末段 {game['city_transfers']} 次城权变化，"
                  f"{game['cities_with_changed_final_owner']} 座首尾归属改变。单轮耗时 P95 为 {game['round_elapsed_ms_p95']} ms。"]
        balance = game["unit_balance"]
        lines.append(f"- 核对各国部队数 {balance['checked']} 次，征募与移除记录有 {balance['mismatches']} 处差额。")
        if balance["mismatches"]:
            case = balance["examples"][0]
            lines.append(f"- 暂缓用本局移除数判断损耗。首处差额在 R{case['round']} 席位 {case['seat']}，"
                         f"上次 {case['previous']}，新建 {case['created']}，移除 {case['removed']}，现有 {case['current']}。")
        entries = game["guarded_entries"]
        if entries is None:
            lines.append("- 本局无可核对的二梯队接应记录，不能从普通移动推定。")
        else:
            arrivals = sum(e["arrived"] for e in entries)
            rejected = sum(e["phase"] == "rejected" for e in entries)
            lines.append(f"- 电脑接应命令 {len(entries)} 条，原部队到位 {arrivals} 次，结算拒绝 {rejected} 次，"
                         f"已执行但未见原部队到位 {len(entries)-arrivals-rejected} 次。")
        for country, stats in sorted(game["economy"].items(), key=lambda e: -e[1]["without_units"])[:3]:
            if stats["without_units"]:
                lines.append(f"- {country} 有城无兵的最长连续轮初为 R{stats['from_round']}–R{stats['to_round']}，"
                             f"共 {stats['without_units']} 轮。存续期内缺粮轮初 {stats['food_zero']} 次。")
    output = Path(output)
    output.mkdir()
    (output / "summary.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    (output / "summary.json").write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print("\n".join(lines[:6]))
    return data
