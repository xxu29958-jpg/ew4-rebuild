"""Trace the four original campaigns. Read-only TSV input, no game runner."""
from collections import Counter
from pathlib import Path
import csv
import hashlib
import sys


def rows(path):
    with path.open(encoding="utf8", newline="") as source:
        yield from csv.DictReader(source, delimiter="\t")


def write(folder, table, data):
    with (folder / ("food57-" + table + ".tsv")).open("x", encoding="utf8", newline="") as stream:
        out = csv.DictWriter(stream, list(data[0]), delimiter="\t", lineterminator="\n")
        out.writeheader()
        out.writerows(data)


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def contacts(game, seat, run, output):
    folder = run / game
    hashes = output["files"]
    for name in ("commands", "rounds", "country-turns", "exchanges", "cities"):
        hashes.append(dict(game=game, file=name, sha256=digest(folder / (name + ".tsv"))))
    times = {int(r["round"]): r for r in rows(folder / "country-turns.tsv") if int(r["country"]) == seat}
    states = {int(r["round"]): r for r in rows(folder / "rounds.tsv") if int(r["seat"]) == seat}
    own = []
    moves = []
    trades = []
    counts = Counter()
    for r in rows(folder / "commands.tsv"):
        kind, who = r["kind"], int(r["seat"])
        if who == seat:
            step, turn = int(r["step"]), int(r["round"])
            assert int(times[turn]["first_step"]) < step <= int(times[turn]["next_step"])
            own.append(r)
            counts[turn] += 1
            if kind == "13" and r["card"] in ("2", "3"):
                trades.append(r)
        if kind == "1":
            moves.append(r)
    last = trades[-1]
    anchor, market = int(last["round"]), last["source"]
    assert last["source"] == last["target"]
    attacks = [r for r in rows(folder / "exchanges.tsv") if r["applied"] == "1"]
    fights = [r for r in attacks if seat in (int(r["seat"]), int(r["defender"]))]
    captures = [r for r in rows(folder / "cities.tsv") if seat in (int(r["previous_seat"]), int(r["new_seat"]))]
    last_stock = max(i for i, r in states.items() if int(r["food"]) > 0)
    last_march = max(int(r["round"]) for r in own if r["kind"] == "1")
    last_attack = max(int(r["round"]) for r in fights if int(r["seat"]) == seat)
    last_command = int(own[-1]["round"])
    last_ports = max(i for i, r in states.items() if int(r["ports"]) > 0)
    end = max(states)
    assert end == 1000 and len(states) == end and all(int(states[i]["food"]) == 0 for i in range(last_stock + 1, end + 1))
    summary = dict(game=game, seat=seat, last_trade=anchor, trade_step=last["step"], market=market,
                   last_port_opening=last_ports, last_stock=last_stock, last_march=last_march, last_attack=last_attack,
                   last_command=last_command, command_step=own[-1]["step"], command_kind=own[-1]["kind"],
                   command_card=own[-1]["card"], final=end, silent_rounds=end - 1 - last_command,
                   total_commands=len(own), total_trades=len(trades),
                   trades_after_port=sum(int(r["round"]) > last_ports for r in trades))
    output["history"].append(summary)
    window = set()
    for center in (anchor, last_ports, last_stock, last_march, last_attack, last_command):
        window.update(range(center - 2, center + 4))
    window.add(end)
    for i in sorted(window.intersection(states)):
        r = states[i]
        output["windows"].append(dict(game=game, seat=seat, round=i, country=r["country"], stock=r["food"],
            money=r["gold"], industry=r["industry"], troops=r["units"], cities=r["cities"], ports=r["ports"],
            target=r["target"], cmd=counts[i], movement=sum(a["kind"] == "1" and int(a["round"]) == i for a in own),
            trade=sum(int(a["round"]) == i for a in trades),
            attack=sum(int(a["round"]) == i and int(a["seat"]) == seat for a in fights),
            received=sum(int(a["round"]) == i and int(a["defender"]) == seat for a in fights)))
    details = []

    def event(r, kind, who, origin, target, other=-1, card=-1, actor=0, victim=0, own_loss=0, hit=0, remaining=-1):
        details.append(dict(game=game, seat=seat, step=int(r["step"]), round=int(r["round"]), kind=kind,
            who=who, origin=origin, target=target, other=other, card=card, actor=actor, victim=victim,
            actor_loss=own_loss, victim_loss=hit, victim_after=remaining,
            capture_flag=int("city_capture" in r.get("context_flags", "").split("|"))))

    for r in own:
        if int(r["round"]) < anchor - 3 and int(r["round"]) not in (last_march, last_command):
            continue
        if r["kind"] == "13" and r["card"] in ("2", "3"):
            event(r, "buy", seat, r["source"], r["target"], card=r["card"])
        elif r["kind"] in ("4", "15", "17"):
            event(r, "command_" + r["kind"], seat, r["source"], r["target"], card=r["card"])
    last_move_step = next(r['step'] for r in reversed(own) if r['kind'] == '1')
    reach_end = max(anchor + 12, last_ports + 3)
    for r in moves:
        touches = r["source"] == market or r["target"] == market
        if (touches and anchor - 3 <= int(r["round"]) <= reach_end) or (
                int(r["seat"]) == seat and r["step"] == last_move_step):
            event(r, "move", r["seat"], r["source"], r["target"])
    for r in attacks:
        touches = r["source"] == market or r["target"] == market
        near = int(r["round"]) in (anchor - 1, anchor, anchor + 1, anchor + 2, last_attack)
        if (touches and anchor - 3 <= int(r["round"]) <= reach_end) or (
                near and seat in (int(r["seat"]), int(r["defender"]))):
            event(r, "attack", r["seat"], r["source"], r["target"], r["defender"], actor=r["actor"],
                  victim=r["victim"], own_loss=r["actor_loss"], hit=r["victim_loss"],
                  remaining=max(0, int(r["victim_hp"]) - int(r["victim_loss"])))
    for r in captures:
        if int(r["round"]) >= anchor - 3 and (int(r["round"]) <= last_command + 2 or r["tile"] == market):
            event(r, "city", r["new_seat"], -1, r["tile"], r["previous_seat"])
    output["events"].extend(sorted(details, key=lambda r: r["step"]))


def main():
    run, dest = map(Path, sys.argv[1:3])
    e = Path(__file__).resolve().parent if len(sys.argv) == 3 else Path(sys.argv[3])
    ledger = {r["game"]: r["original_save_sha256"] for r in rows(e / "return43-pairs.tsv")}
    cases = [(r["game"], int(r["seat"])) for r in rows(e / "renew56-seats.tsv")
             if r["arm"] == "new" and int(r["troops"]) and r["troops"] == r["broken"]]
    assert len(cases) == 4
    output = {name: [] for name in ("history", "events", "windows", "files")}
    for game, seat in cases:
        assert digest(run / game / "final.ew4save") == ledger[game]
        contacts(game, seat, run, output)
    for name, records in output.items():
        write(dest, name, records)


if __name__ == "__main__":
    main()
