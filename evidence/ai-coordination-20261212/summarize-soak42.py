"""Read one finished f07076c audit, the closed logs and existing limit tables.

No simulation, save edits, subprocesses or network. Write a new output directory.
"""
from collections import Counter, defaultdict
from pathlib import Path
import argparse
import csv
import hashlib
import json
import re


BUILD = "f07076c2e17533f6a07ade9bb2e25f4a4df0e9ec"
MANIFEST = "2e5a2d7dd177db8b86623365140974f02c52f90333358b283a81c0a582fcd8a9"


def rows(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        for row in csv.DictReader(stream, delimiter="\t"):
            if None in row or None in row.values():
                raise ValueError(f"Incomplete {path.name}")
            yield row


def write(path, data):
    with path.open("x", encoding="utf-8", newline="") as stream:
        out = csv.DictWriter(stream, fieldnames=list(data[0]), delimiter="\t", lineterminator="\n")
        out.writeheader()
        out.writerows(data)


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def reconcile(root, summary, saved):
    events = [json.loads(line) for line in (root / "timeline.jsonl").read_bytes().splitlines()]
    begin, end = events[0], events[-1]
    assert begin["event"] == "begin" and begin["build"] == summary["build"] == BUILD
    assert begin["manifest_sha256"] == MANIFEST and begin["operators"] == "11"
    assert begin["sha256"] == sha(root / "ew4-playthrough.exe")
    assert begin["client_hashes"]["activation"] == sha(root / "activation.json")
    # Preserve the failed continuity verdict. Only the closed games can be studied.
    assert end["event"] == "finished" and end["reason"] == summary["stop"] == "space_floor"
    assert events[-2]["event"] == "space_floor" and summary["errors"] == ["space_floor"]
    assert summary["frozen"] and not summary["duration_ok"] and not summary["final_run_verified"]
    assert all(summary[k] == end[k] for k in ("wall_s", "awake_s"))
    assert 0 < end["wall_s"] < 86400 and abs(end["wall_s"] - end["awake_s"]) <= 20
    max_gap = max(b["wall_s"] - a["wall_s"] for a, b in zip(events, events[1:]))
    assert max_gap <= 90
    starts = [r for r in events if r["event"] == "game_start"]
    ends = [r for r in events if r["event"] == "game_end"]
    games = summary["games"]
    assert len(games) == len(ends) == len(saved)
    tail = summary["unfinished_game"]
    assert [x["name"] for x in starts] == [g["name"] for g in games] + ([tail] if tail else [])
    assert tail and not any(x["event"] == "deadline_current_game_incomplete" for x in events)
    for i, (g, s, e) in enumerate(zip(games, saved, ends)):
        name = g["name"]
        assert re.fullmatch(r"g\d{4}-[012]-\d{1,10}", name) and name == s["game"]
        assert name == f"g{i:04}-{starts[i]['seat']}-{starts[i]['seed']}"
        assert int(s["seat"]) == int(g["seat"]) == starts[i]["seat"]
        assert e["terminal_sha256"] == s["terminal_sha256"]
        assert e["result"]["steps"] == g["observed_steps"]
        assert e["result"]["round"] == g["final_snapshot_round"] == int(s["final_round"])
        assert e["result"]["player_won"] is g["player_won"] and g["campaign_ended"]
        assert g["winner_witness"] == "final.ew4save" and g["surviving_countries"] == int(s["surviving_seats"])
        assert g["unit_balance"]["mismatches"] == 0
        assert g["combat"] is not None and g["guarded_entries"] is not None
        if s["save_condition"] == "battle_round_limit_exceeded":
            assert int(s["round_limit"]) == 999 and g["last_played_round"] == 999
            assert int(s["final_round"]) == 1000 and not g["player_won"]
        if s["save_condition"] == "human_eliminated":
            assert s["seat_defeated"] == "True" and not g["player_won"]
    print(begin["utc"], end["utc"], "largest event gap", round(max_gap, 3))
    print("Timeline", sha(root / "timeline.jsonl"), "summary", sha(root / "report/summary.json"))


def audit_row(g, s):
    combat, entries = g["combat"], g["guarded_entries"]
    fields = ("active_openings", "gold_zero", "industry_zero", "food_zero", "rebuilt_after_gap")
    total = Counter()
    for pair in combat["pairs"]:
        for direction in ("a_to_b", "b_to_a"):
            total.update(pair[direction])
    assert total["attacks"] == combat["applied"]
    counts = {k: sum(x.get(k, 0) for x in g["economy"].values()) for k in fields}
    gaps = {country: x.get("without_units", 0) for country, x in g["economy"].items()}
    assert len(gaps) == 32
    longest = max(gaps, key=gaps.get)
    focal = ("fra", "gbr", "aus")[int(s["seat"])]
    return dict(game=g["name"], focal=focal, won=int(g["player_won"]), played=g["last_played_round"],
                steps=g["observed_steps"], balance_checks=g["unit_balance"]["checked"],
                units_checked=combat["units_checked"], attacks=combat["applied"], rejected=combat["rejected"],
                target_kills=total["target_kills"], attacker_deaths=total["attacker_deaths"],
                both_rounds=sum(x["both_initiated"] for x in combat["pairs"]),
                guarded=len(entries), arrived=sum(e["arrived"] for e in entries),
                refused=sum(e["phase"] == "rejected" for e in entries), **counts,
                with_gap=sum(d > 0 for d in gaps.values()), focal_gap=gaps[focal],
                longest_country=longest if gaps[longest] else "-", longest_gap=gaps[longest],
                round_p95_ms=g["round_elapsed_ms_p95"], peak_planning_p95_us=g["planning_p95_us_max"])


def combat_breakdown(g, label):
    sides = defaultdict(Counter)
    groups = Counter()
    for x in g["combat"]["pairs"]:
        if x["window"] != label:
            continue
        a, b = x["a"], x["b"]
        left, right = x["a_to_b"], x["b_to_a"]
        both = x["both_initiated"]
        assert 0 <= both <= min(left["attacks"], right["attacks"]) and a != b
        groups["opponents"] += 1
        groups["two_ways"] += min(left["attacks"], right["attacks"]) > 0
        groups["both_rounds"] += both
        for who, other, side in ((a, b, left), (b, a, right)):
            sides[who].update(side)
            sides[who]["both_rounds"] += both
            sides[other]["received"] += side["attacks"]
            sides[other]["taken"] += side["direct_loss"]
            sides[who]["taken"] += side["counter_loss"]
            sides[other]["lost_as_target"] += side["target_kills"]
    return groups, sides


def read_states(folder, last, first=1):
    # The end-of-battle write may repeat the final round. Keep the first opening.
    boards = {}
    snapshots = rows(folder / "rounds.tsv")
    metrics = rows(folder / "theater-metrics.tsv")
    for board, metric in zip(snapshots, metrics, strict=True):
        turn = int(board["round"])
        if turn > last:
            break
        if turn < first:
            continue
        assert all(board[k] == metric[k] for k in ("round", "seat", "country"))
        seat = int(board["seat"])
        boards.setdefault((turn, seat), {**board, **metric})
    assert len(boards) == 32 * (last - first + 1)
    return boards


def posture(span):
    active = [r for r in span if r["defeated"] == "0"]
    fields = ("isolated_units", "disrupted_cities", "assigned_reserves", "cross_theater_reserves",
              "adv_directives", "def_directives")
    return dict(alive=len(active), wars=sum(int(r["active_wars"]) > 0 for r in active),
                armed=sum(int(r["units"]) > 0 for r in active),
                gold0=sum(r["gold"] == "0" for r in active), industry0=sum(r["industry"] == "0" for r in active),
                food0=sum(r["food"] == "0" for r in active),
                **{k: sum(int(r[k]) for r in active) for k in fields})


def compare_openings(folder, g):
    # Both windows require 40 complete rounds and the next opening.
    if g["final_snapshot_round"] <= 120 or g["last_played_round"] < 120:
        return
    states = read_states(folder, 121)
    frames = {(f["round"], f["country"]): f for f in g["openings"]}
    changes = list(rows(folder / "cities.tsv"))
    for first in (1, 41, 81):
        last = first + 39
        groups, sides = combat_breakdown(g, f"{first}-{last}")
        city = defaultdict(list)
        for event in changes:
            if first <= int(event["round"]) <= last:
                city[event["tile"]].append(event)
        # Eligible losses must have three full rounds left in this window.
        eligible = recaptured = net = 0
        for chain in city.values():
            assert all(x["new_seat"] == y["previous_seat"] for x, y in zip(chain, chain[1:]))
            net += chain[-1]["new_seat"] != chain[0]["previous_seat"]
            for i, event in enumerate(chain):
                r = int(event["round"])
                if int(event["previous_seat"]) >= 0 and r <= last - 3:
                    eligible += 1
                    recaptured += any(x["new_seat"] == event["previous_seat"] and int(x["round"]) <= r + 3
                                      for x in chain[i + 1:])
        fiscal = Counter()
        for s in range(32):
            opening, next_open = states[first, s], states[last + 1, s]
            span = [states[r, s] for r in range(first, last + 1)]
            name = opening["country"]
            assert name == next_open["country"]
            if last in (40, 120):
                frame = frames[last, name]
                assert all(frame[k] == int(span[-1][k]) for k in ("cities", "units", "strength", "gold", "industry", "food"))
            current = posture(span)
            side = sides[name]
            created = sum(int(states[r + 1, s]["units_created"]) for r in range(first, last + 1))
            removed = sum(int(states[r + 1, s]["units_removed"]) for r in range(first, last + 1))
            assert int(opening["units"]) + created - removed == int(next_open["units"])
            fiscal.update(current)
            fiscal.update(side)
            fiscal.update(created=created, removed=removed, engaged=int(side["attacks"] + side["received"] > 0),
                          unopposed=int(side["received"] > 0 and not side["attacks"]),
                          active_end=int(next_open["defeated"] == "0"))
        assert fiscal["attacks"] == fiscal["received"] and fiscal["both_rounds"] == 2 * groups["both_rounds"]
        assert fiscal["taken"] == fiscal["direct_loss"] + fiscal["counter_loss"]
        assert fiscal["lost_as_target"] == fiscal["target_kills"]
        assert fiscal["target_kills"] + fiscal["attacker_deaths"] <= fiscal["removed"]
        selected = ("attacks", "target_kills", "attacker_deaths", "shared_targets", "direct_loss", "counter_loss",
                    "engaged", "unopposed", "active_end", "created", "removed", *current.keys())
        yield dict(game=g["name"], first=first, last=last, pairs=groups["opponents"], mutual=groups["two_ways"],
                   both_rounds=groups["both_rounds"], transfers=sum(map(len, city.values())), changed_owner=net,
                   eligible=eligible, recaptured=recaptured, **{k: fiscal[k] for k in selected})


def participants(g):
    """Extract the three focal countries' head-to-head results in the same cohort."""
    for p in g["combat"]["pairs"]:
        if p["window"] not in {"1-40", "41-80", "81-120"}:
            continue
        if {p["a"], p["b"]} <= {"fra", "gbr", "aus"}:
            left, right = p["a_to_b"], p["b_to_a"]
            yield dict(game=g["name"], window=p["window"], a=p["a"], b=p["b"],
                       a_attacks=left["attacks"], b_attacks=right["attacks"], both=p["both_initiated"],
                       a_taken=left["counter_loss"] + right["direct_loss"],
                       b_taken=right["counter_loss"] + left["direct_loss"],
                       a_target_kills=left["target_kills"], b_target_kills=right["target_kills"])


def routes(path, first=900):
    """Count recorded move commands. The log has no persistent mover ID or movement outcome."""
    with path.open("rb") as stream:
        header = stream.readline().decode("utf-8-sig").strip().split("\t")
        start = stream.tell()
        end = stream.seek(0, 2)
        # Read only the relevant suffix of each large closed command log.
        remainder = b""
        previous = 1000
        while end > start:
            n = min(1024 * 1024, end - start)
            end -= n
            stream.seek(end)
            lines = (stream.read(n) + remainder).split(b"\n")
            remainder = lines.pop(0) if end > start else b""
            for line in reversed(lines):
                if not line:
                    continue
                fields = dict(zip(header, line.decode("utf-8").rstrip("\r").split("\t"), strict=True))
                turn = int(fields["round"])
                if turn < first:
                    return
                assert turn <= previous and turn <= 999
                previous = turn
                if fields["kind"] in ("1", "move"):
                    yield (int(fields["seat"]), turn, fields["source"], fields["target"], fields["unit_cat"])


def late_posture(folder, w):
    states = read_states(folder, 1000, 900)
    outgoing, incoming = Counter(), Counter()
    for row in rows(folder / "exchanges.tsv"):
        if 900 <= int(row["round"]) <= 999 and row["applied"] == "1":
            outgoing[int(row["seat"])] += 1
            incoming[int(row["defender"])] += 1
    assert sum(outgoing.values()) == int(w["settled"])
    moves, eligible, reverses = Counter(), Counter(), Counter()
    movement = Counter(routes(folder / "commands.tsv"))
    for (seat, r, a, b, category), count in movement.items():
        moves[seat] += count
        if r < 999 and a != b:
            eligible[seat] += count
            reverses[seat] += min(count, movement[seat, r + 1, b, a, category])
    quiet, peace, no_force = set(), set(), set()
    for seat in range(32):
        start, end = states[900, seat], states[1000, seat]
        span = [states[r, seat] for r in range(900, 1000)]
        name = end["country"]
        assert start["country"] == name
        data = posture(span)
        living = end["defeated"] == "0"
        empty = living and all(int(s["cities"]) and not int(s["units"]) for s in [*span, end])
        if empty:
            no_force.add(name)
        if living and not (incoming[seat] or outgoing[seat]):
            if data["wars"] == 100:
                quiet.add(name)
            if data["wars"] == 0:
                peace.add(name)
        yield dict(game=folder.name, country=name, surviving=int(living), vacant_army=int(empty),
                   start_units=start["units"], end_units=end["units"], cities=end["cities"],
                   gold=end["gold"], industry=end["industry"], food=end["food"],
                   attacks=outgoing[seat], received=incoming[seat], move_cmds=moves[seat],
                   eligible_moves=eligible[seat], reverse_next=reverses[seat], **data)
    for key, names in (("idle_wars", quiet), ("idle_peace", peace), ("no_force_with_city", no_force)):
        assert names == set(w[key].split(",")) - {"-"}, (folder.name, key, names, w[key])


def save_witnesses(root, dest, summary, tails):
    games = summary["games"]
    entries = [dict(game=g["name"], **e) for g in games for e in g["guarded_entries"]]
    last = []
    for game in games:
        if game["name"] not in tails:
            continue
        for p in game["combat"]["last_50"]:
            a, b = p["a_to_b"], p["b_to_a"]
            last.append(dict(game=game["name"], a=p["a"], b=p["b"], a_attacks=a["attacks"],
                             b_attacks=b["attacks"], both=p["both_initiated"],
                             a_taken=a["counter_loss"] + b["direct_loss"],
                             b_taken=b["counter_loss"] + a["direct_loss"]))
    write(dest / "soak42-entries.tsv", entries)
    write(dest / "soak42-last50.tsv", last)
    events = [json.loads(line) for line in (root / "timeline.jsonl").read_bytes().splitlines()]
    receipt = {k: v for k, v in summary.items() if k != "games"}
    receipt.update(completed=len(games), started=events[0]["utc"], finished=events[-1]["utc"],
                   max_gap_s=round(max(b["wall_s"] - a["wall_s"] for a, b in zip(events, events[1:])), 3),
                   last_sample=next(x for x in reversed(events) if x["event"] == "sample"),
                   supervisor=events[0]["script"], manifest_sha256=MANIFEST, operators=events[0]["operators"],
                   clients=events[0]["client_hashes"], observer=events[0]["sha256"],
                   timeline_sha256=sha(root / "timeline.jsonl"), summary_sha256=sha(root / "report/summary.json"))
    with (dest / "soak42-run.json").open("x", encoding="utf8", newline="\n") as out:
        json.dump(receipt, out, indent=2)
        out.write("\n")


def main(root, evidence, dest):
    if not __debug__:
        raise RuntimeError("Assertions must be enabled")
    raw = root / "report/summary.json"
    data = raw.read_bytes()
    snapshot_digest = hashlib.sha256(data).hexdigest()
    summary = json.loads(data)
    saved = list(rows(evidence / "limit32-games.tsv")) + list(rows(evidence / "soak42-games.tsv"))
    windows = list(rows(evidence / "limit32-windows.tsv")) + list(rows(evidence / "soak42-windows.tsv"))
    reconcile(root, summary, saved)
    limits = [s["game"] for s in saved if s["save_condition"] == "battle_round_limit_exceeded"]
    assert [(w["game"], int(w["first"]), int(w["last"])) for w in windows] == [
        (n, r, r + 99) for n in limits for r in (1, 900)]
    audit, cohorts, late, pairs = [], [], [], []
    tails = {w["game"]: w for w in windows if w["first"] == "900"}
    for game, save in zip(summary["games"], saved, strict=True):
        folder = root / game["name"]
        assert folder.resolve().parent == root.resolve()
        audit.append(audit_row(game, save))
        trilogy = list(compare_openings(folder, game))
        if trilogy:
            cohorts.extend(trilogy)
            pairs.extend(participants(game))
        if game["name"] in tails:
            late.extend(late_posture(folder, tails[game["name"]]))
    assert len(late) == 32 * len(limits)
    assert sha(raw) == snapshot_digest
    dest.mkdir()
    save_witnesses(root, dest, summary, tails)
    for prefix, table in (("audit", audit), ("cohort", cohorts), ("late", late), ("duels", pairs)):
        write(dest / f"soak42-{prefix}.tsv", table)
        print(prefix, len(table))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("run", "evidence", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    main(args.run, args.evidence, args.output)
