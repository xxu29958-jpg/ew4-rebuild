"""Metric-local population closure. All functions return a witness cell, never an imputed zero."""

from collections import Counter, defaultdict
from statistics import median, stdev

from .experience import _alive_at_snapshot, winner_trajectory
from .io_and_identity import (
    COMMAND_KIND_NORMALIZE,
    HIGH_LEVERAGE_CONTEXT_TOKENS,
    HIGH_LEVERAGE_KINDS,
    LEGACY_COARSE_KINDS,
    TACTICAL_CLASSES,
    _parse_flag_tokens,
    _power_index,
    normalized_shannon_entropy,
    pearson_r,
)
from .observatory_v2_probe import probe, settled
from .observatory_v2_sources import Gap, canonical, digest, mark, missing, number, ratio


def path_events(run, seat, window=None):
    first, stop = window or (run.open, run.stop)
    key = ("city_events", seat, first, stop)
    if key in run.cache:
        return run.cache[key]
    rows = run.table("cities").require("step round tile previous_seat new_seat")
    seats = run.roster if seat is None else (seat,)
    gains, losses = Counter(), Counter()
    result = []
    seen = set()
    for row in rows:
        previous, new = number(row, "previous_seat"), number(row, "new_seat")
        if seat is not None and seat not in (previous, new):
            continue
        rnd, step, tile = (number(row, f, 0) for f in ("round", "step", "tile"))
        if (
            rnd not in run.rounds
            or (step, tile) in seen
            or previous == new
            or not (-1 <= previous <= 31 and -1 <= new <= 31)
        ):
            raise Gap(f"{row['_ref']} city transfer key, owner or window conflict")
        if not first <= rnd < stop:
            continue
        seen.add((step, tile))
        gains[new, rnd] += 1
        losses[previous, rnd] += 1
        result.append((step, tile, new, previous, rnd))
    for s in seats:
        prev = number(run.snapshot("rounds", s, first, "cities"), "cities", 0)
        for rnd in range(first, stop):
            row = run.snapshot("rounds", s, rnd + 1, "city_gains city_losses cities")
            g, l, c = (number(row, f, 0) for f in ("city_gains", "city_losses", "cities"))
            if (g, l, c - prev) != (gains[s, rnd], losses[s, rnd], gains[s, rnd] - losses[s, rnd]):
                raise Gap(f"cities.tsv / rounds.tsv seat={s} R{rnd} transfer totals disagree")
            prev = c
    run.cache[key] = sorted(result)
    return run.cache[key]


def city(metric, d, run, plan):
    seat = d["seat"]
    if metric == "final_cities":
        try:
            row = run.snapshot("rounds", seat, run.cutoff, "cities")
        except Gap:
            proof = run.settlement
            if not proof.snapshot_closed or proof.closing_round != run.cutoff:
                raise
            row = next(
                r
                for r in reversed(proof.tables["rounds.tsv"])
                if r["seat"] == str(seat) and r["round"] == str(run.cutoff)
            )
        return mark(number(row, "cities", 0), checkpoint=run.cutoff)
    if metric in ("seat_city_gains", "seat_city_losses"):
        field = metric.removeprefix("seat_")
        try:
            n = sum(number(run.snapshot("rounds", seat, r + 1, field), field, 0) for r in run.rounds)
            return mark(n, source="rounds.tsv." + field)
        except Gap:
            if not run.sealed("cities"):
                raise
            direction = "new_seat" if field == "city_gains" else "previous_seat"
            events = run.table("cities").require("round step tile " + direction)
            ids = [
                (number(r, "step", 0), number(r, "tile", 0))
                for r in events
                if r[direction] == str(seat) and number(r, "round") in run.rounds
            ]
            if len(set(ids)) != len(ids):
                raise Gap("cities.tsv duplicate transfer in focal direction")
            return mark(len(ids), source="cities.tsv." + direction)
    events = path_events(
        run, None if d.get("scope") == "global" or metric == "decisive_breakthrough_rate" else seat
    )
    if metric == "decisive_breakthrough_rate":
        owners = defaultdict(list)
        for _, tile, new, old, _ in events:
            if not owners[tile]:
                owners[tile].append(old)
            owners[tile].append(new)
        n = sum(x[0] != x[-1] for x in owners.values())
        return mark(n / max(1, len(events)), n, len(events))
    captured, owners, milestones = set(), set(), []
    for _, tile, new, _, _ in events:
        if d.get("scope") == "global" or new == seat:
            captured.add(tile)
            owners.add((tile, new))
        if not milestones or milestones[-1] != [tile, new]:
            milestones.append([tile, new])
    return mark(
        len(captured),
        tiles=sorted(captured),
        owner_tiles=sorted(map(list, owners)),
        milestones=milestones,
        events=len(events),
    )


def snapshot(metric, d, run, plan):
    seat, rnd = d["seat"], d["checkpoint"]
    if rnd > run.stop or rnd < run.open:
        raise Gap(f"checkpoint R{rnd} outside observed R{run.open}..{run.stop}", "censored")
    if metric == "assigned_reserves":
        return mark(
            number(run.snapshot("theater-metrics", seat, rnd, "assigned_reserves"), "assigned_reserves", 0)
        )
    alive = run.snapshot("rounds", seat, rnd, "defeated units cities")
    if not _alive_at_snapshot(alive):
        cell = missing(f"seat={seat} R{rnd} defeated/outside at-risk population", "not_applicable")
        cell["support"]["at_risk"] = 0
        return cell
    name = run.snapshot("theater-metrics", seat, rnd, "doctrine")["doctrine"]
    if not name:
        raise Gap(f"theater-metrics.tsv.doctrine seat={seat} R{rnd}")
    return mark(name, at_risk=1)


def command_signature(rows):
    return digest(canonical([{k: v for k, v in row.items() if k != "_ref"} for row in rows]))


def commands(run, seat):
    key = ("commands", seat)
    if key in run.cache:
        return run.cache[key]
    t = run.table("commands")
    rows = t.require("round step seat kind source target")
    selected = [r for r in rows if seat is None or r["seat"] == str(seat)]
    if seat is None:
        if not run.sealed("commands"):
            for s in run.roster:
                commands(run, s)
    elif not run.sealed("commands"):
        expected = run.config.get("command_domains", {}).get(str(seat))
        if expected:
            if command_signature(selected) != expected:
                raise Gap(f"commands.tsv seat={seat} command domain differs from complete tape")
        else:
            # A command tape is sparse. The independent global settlement count covers AI rows.
            timing = {
                number(r, "round"): number(r, "settlements", 0)
                for r in run.table("timing").require("round settlements")
            }
            delegated = Counter(
                number(r, "round")
                for r in rows
                if r.get("delegated") == "1" or "delegated" not in r and r["kind"].isdigit()
            )
            if seat == run.seat:
                ends = {
                    number(r, "round")
                    for r in selected
                    if r["kind"] == "end" and r.get("delegated", "0") == "0"
                }
                turns = run.table("country-turns")
                windows = {
                    number(r, "round"): number(r, "next_step")
                    for r in turns.rows
                    if r.get("country") == str(seat)
                }
                last = max((number(r, "step") for r in rows), default=-1)
                if any(r not in ends and (r not in windows or last < windows[r]) for r in run.rounds):
                    raise Gap(f"commands.tsv seat={seat} missing focal end or country-turns.tsv window")
            elif any(timing.get(r) != delegated[r] for r in run.rounds):
                raise Gap(
                    f"commands.tsv and timing.tsv AI settlement counts disagree R{run.open}..{run.stop - 1}"
                )
    if any(number(r, "round") not in run.rounds for r in selected) or len(
        {r["step"] for r in selected}
    ) != len(selected):
        raise Gap(f"commands.tsv seat={seat} duplicate command or invalid round")
    run.cache[key] = selected
    return selected


def workload(metric, d, run, plan):
    s = d["seat"]
    if (
        metric == "delegation_offload_ratio"
        and {"player_sector_units", "delegated_units"} <= run.table("theater-metrics").columns
    ):
        # An optional, header-only ledger supplies no observations.
        if any(r.get("seat") == str(s) for r in run.table("theater-metrics").rows):
            rows = [
                run.snapshot("theater-metrics", s, r, "player_sector_units delegated_units")
                for r in run.rounds
            ]
            a = sum(number(r, "delegated_units", 0) for r in rows)
            total = a + sum(number(r, "player_sector_units", 0) for r in rows)
            return mark(a / max(1, total), a, total)
    rows = commands(run, s)
    manual, auto, high = Counter(), 0, 0
    captures = None
    for r in rows:
        kind = COMMAND_KIND_NORMALIZE.get(r["kind"], r["kind"])
        if kind == "end" or kind == "move" and r["source"] == r["target"]:
            continue
        if r.get("delegated", str(int(r["kind"].isdigit()))) == "1":
            auto += 1
            continue
        rnd = number(r, "round")
        manual[rnd] += 1
        if (
            kind in HIGH_LEVERAGE_KINDS
            or r.get("tactical_class") in TACTICAL_CLASSES
            or (_parse_flag_tokens(r.get("context_flags")) & HIGH_LEVERAGE_CONTEXT_TOKENS)
        ):
            high += 1
        elif (
            metric == "high_leverage_decision_ratio"
            and kind == "move"
            and not {"tactical_class", "context_flags"} & r.keys()
        ):
            if captures is None:
                captures = {(e[4], e[1]) for e in path_events(run, s) if e[2] == s}
            high += (rnd, number(r, "target")) in captures
    total = manual.total()
    if metric == "human_apt_median":
        values = [
            manual[r]
            for r in run.rounds
            if _alive_at_snapshot(run.snapshot("rounds", s, r, "units cities defeated"))
        ]
        return mark(median(values) if values else 0, workload_by_round=values)
    if metric == "high_leverage_decision_ratio":
        return mark(high / max(1, total), high, total)
    return mark(auto / max(1, auto + total), auto, auto + total)


def legacy(metric, d, run, plan):
    if metric == "tactical_entropy":
        rows = commands(run, None)
        tactical = "tactical_class" in run.table("commands").columns
        cats = TACTICAL_CLASSES if tactical else LEGACY_COARSE_KINDS
        counts = Counter(
            r.get("tactical_class") if tactical else COMMAND_KIND_NORMALIZE.get(r["kind"]) for r in rows
        )
        counts = {k: counts[k] for k in cats}
        return mark(normalized_shannon_entropy(counts, len(cats)), classes=counts)
    fields = {
        "swing_volatility": "cities strength",
        "ludii_drama": "cities strength",
        "surge_territorial_coupling": "kills units_removed city_gains city_losses",
        "all_belligerent_idle_ratio": "cities units defeated mission",
    }[metric]
    frames = {
        r: {s: run.snapshot("rounds", s, r, fields) for s in run.roster}
        for r in range(run.open, run.stop + 1)
    }
    if metric == "all_belligerent_idle_ratio":
        active = {
            (number(r, "seat"), number(r, "round"))
            for r in commands(run, None)
            if r["kind"] != "end"
            and not (COMMAND_KIND_NORMALIZE.get(r["kind"]) == "move" and r["source"] == r["target"])
        }
        active_rounds = [
            (s, r) for r in run.rounds for s, row in frames[r].items() if _alive_at_snapshot(row)
        ]
        idle = sum(
            p not in active and number(frames[p[1]][p[0]], "mission") not in (1, 2) for p in active_rounds
        )
        return mark(idle / max(1, len(active_rounds)), idle, len(active_rounds))
    if metric == "surge_territorial_coupling":
        agg = [
            [sum(number(row, k) for row in frame.values()) for k in fields.split()]
            for frame in frames.values()
        ]
        x = [max(0, b[0] - a[0]) + b[1] for a, b in zip(agg, agg[1:])]
        y = [b[2] + b[3] for b in agg[1:]]
        if len(y) >= 3:
            return mark(pearson_r(x[:-1], [a + b for a, b in zip(y, y[1:])]))
        return mark(pearson_r(x, y) if len(y) >= 2 else 0.0)
    powers = {
        r: {s: _power_index(number(row, "cities", 0), number(row, "strength", 0)) for s, row in f.items()}
        for r, f in frames.items()
    }
    if metric == "ludii_drama":
        winner = run.settlement.metadata["eventual_winner_seat"]
        if winner is None:
            raise Gap("final.ew4save / rounds.tsv: no verified eventual winner at cutoff", "censored")
        return mark(winner_trajectory(powers, winner, len(run.rounds))[0])
    vals = []
    for ps in powers.values():
        focal = ps[d["seat"]]
        others = [v for s, v in ps.items() if s != d["seat"] and v > 0]
        other = sum(others) / len(others) if others else 0.0
        vals.append((focal - other) / (focal + other) if focal + other else 0.0)
    ds = [b - a for a, b in zip(vals, vals[1:])]
    return mark(stdev(ds) if len(ds) >= 2 else 0.0)


def breach_series(metric, d, run, plan):
    s = d["seat"]
    corridor = plan.get("corridors", {}).get(d.get("corridor"))
    if not corridor:
        raise Gap("analysis.plan corridor tile membership and hostility window missing")
    tile_set = set(corridor["tiles"])
    enemies = corridor.get("enemies", {}).get(str(s))
    if enemies is None:
        raise Gap(f"corridor opponent roster missing for seat={s}")
    p = probe(run)
    lag = d.get("tau", 0)
    attacks = [
        c
        for c in commands(run, s)
        if COMMAND_KIND_NORMALIZE.get(c["kind"]) in ("attack", "steady_attack")
        and number(c, "target") in tile_set
        and number(c, "round") < run.stop - lag
    ]
    acts = {
        p.accepted(a)["_ref"]: a
        for a in p.actions.rows
        if a.get("seat") == str(s) and a.get("kind") in ("attack", "steady_attack") and p.accepted(a)
    }
    p.actions.require("step command_id seat target_unit_id city_durability_before inst_present_before")
    p.posts.require("step command_id applied defender_cleared")
    breaches = []
    for c in attacks:
        a = acts.get(c["_ref"])
        if not a:
            raise Gap(f"probe/actions.tsv missing attack at {c['_ref']}")
        out, effect = settled(a, p.post.get((a["step"], a["command_id"])))
        if not out or effect is None:
            raise Gap(f"probe/settlements.tsv missing post-state for {a['command_id']}")
        fortified = number(a, "city_durability_before") >= 0 or a["inst_present_before"] == "1"
        broken = bool(out["fort_tier_drop"]) or out["defender_cleared_or_displaced"] is True
        if (
            fortified
            and broken
            and (
                number(a, "tile_owner_before") in enemies
                or "fortified_target" in _parse_flag_tokens(c.get("context_flags"))
            )
        ):
            breaches.append((number(a, "step"), number(a, "round"), number(a, "to_tile")))
    transfers = [
        e
        for e in path_events(run, s, (run.open + lag, run.stop))
        if e[1] in tile_set and e[2] == s and e[3] in enemies
    ]
    if metric == "capture_conversion":
        complete = converted = censored = 0
        until = {}
        for step, r, t in breaches:
            if until.get(t, -1) >= step:
                continue
            transfer = next((e for e in transfers if e[0] >= step and e[1] == t and e[4] <= r + 3), None)
            if transfer:
                complete += 1
                converted += 1
                until[t] = transfer[0]
            else:
                until[t] = max((a[0] for a in breaches if a[1] <= r + 3), default=step)
                if r + 3 < run.stop:
                    complete += 1
                else:
                    censored += 1
        return ratio(converted, complete, censored=censored)
    x, y = Counter(b[1] for b in breaches), Counter(e[4] for e in transfers)
    rs = list(range(run.open, run.stop - d["tau"]))
    xs, ys = [x[r] for r in rs], [y[r + d["tau"]] for r in rs]
    detail = dict(round_pairs=len(rs), x=xs, y=ys)
    if len(rs) < 3 or len(set(xs)) < 2 or len(set(ys)) < 2:
        cell = missing(
            f"tau={d['tau']} complete round pairs={len(rs)}",
            "insufficient_pairs" if len(rs) < 3 else "constant_series",
        )
        cell["support"] = detail
        return cell
    return mark(pearson_r(xs, ys), **detail)


def surge(metric, d, run, plan):
    p = probe(run)
    events = p.events.require("step round seat event value")
    items = [e for e in events if e["seat"] == str(d["seat"])]
    counts = Counter()
    for row in items:
        if row["event"].startswith("u_"):
            counts[row["event"]] += number(row, "value", 0)
    if not run.sealed("probe/operators"):
        expected = run.config.get("operator_counts")
        if (
            not expected
            or any(counts[k] != v for k, v in expected.items() if k.startswith("u_"))
            or not p.events.ended
            or p.events.bad
        ):
            raise Gap(f"{p.events.name} lacks a closed U event population for seat={d['seat']}")
        masks = Counter((r["step"], r["round"]) for r in items if r["event"] == "effective_mask")
        if masks != Counter((r["step"], r["round"]) for r in p.q.rows if r["seat"] == str(d["seat"])):
            raise Gap("operators.tsv effective-mask opportunities differ from opportunities.tsv")
    opp = counts["u_considered"] + counts["u_no_slot"]
    chosen = arrived = 0
    if counts["u_forecast"]:
        decisions = run.table("national-decisions").require(
            "record_kind event round country candidate_id label chosen reserves"
        )
        run.require_seal("national-decisions")
        for row in decisions:
            if (
                row["country"] != str(d["seat"])
                or row["label"] != "second_echelon_surge"
                or row["chosen"] != "1"
                or row["event"] != "actual_review"
            ):
                continue
            chosen += 1
            rnd = row["round"]
            reviews = [
                r
                for r in run.table("probe/reviews").rows
                if r["round"] == rnd
                and r["seat"] == row["country"]
                and r["candidate"] == row["candidate_id"]
                and len(r["reserves"].split(",")) >= 2
            ]
            if not reviews:
                raise Gap("probe/reviews.tsv lacks selected surge reserve identity")
            run.require_seal("probe/opportunities")
            run.require_seal("probe/actions")
            ids = {(r["sector"], r["chosen_target"], r["reserves"].split(",")[1]) for r in reviews}
            for unit, _, _ in p.units(d["seat"], plan):
                o, a = unit["order_received"], unit["action_executed"]
                if (
                    unit["round"] != int(rnd)
                    or (str(o["sector"]), str(o["target_tile"]), unit["unit_identity"]) not in ids
                    or not a
                    or a["kind"] != "move"
                ):
                    continue
                q = p.qindex[(str(unit["step"]), rnd, row["country"], str(unit["ordinal"]))]
                if (
                    q["order_source"] == "sector_surge"
                    and q["planner_owner"] == "second_echelon_surge"
                    and a["committed"]
                    and a["legal_pre_rng"]
                    and any(
                        e["event"] == "u_verified" and e["step"] == q["step"] and e["round"] == q["round"]
                        for e in items
                    )
                ):
                    if not unit["settlement_outcome"]:
                        raise Gap(f"probe/settlements.tsv lacks surge arrival {a['command_id']}")
                    arrived += 1
                    break
    if not arrived <= chosen <= opp:
        raise Gap("operators.tsv/national-decisions.tsv surge opportunity counts disagree")
    return ratio(
        arrived,
        chosen if metric.endswith("chosen") else opp,
        chosen=chosen,
        arrived=arrived,
        opportunities=opp,
    )
