"""Conditional views of explicitly declared geographies, event populations and sentinel windows."""

from collections import Counter, defaultdict
from statistics import mean

from .observatory_v2_metrics import commands, path_events
from .observatory_v2_probe import probe
from .observatory_v2_sources import Gap, mark, number, ratio


def sentinel(metric, d, run, plan):
    hits = []
    if metric == "round_time_spike":
        ref = plan.get("timing_reference", {})
        if not ref or not run.config.get("load_id") or ref.get("load_id") != run.config["load_id"]:
            raise Gap("timing.tsv lacks matching machine/load/trace reference p99")
        run.require_seal("timing")
        rows = run.table("timing").require("round elapsed_ms")
        samples = {number(r, "round"): number(r, "elapsed_ms", 0) for r in rows}
        for rnd in run.rounds:
            p99 = ref.get("p99_ms_by_round", {}).get(str(rnd))
            if rnd not in samples or p99 is None or p99 <= 0:
                raise Gap(f"timing.tsv R{rnd} or matched phase/load p99 missing")
            if samples[rnd] > 3 * p99:
                hits.append(dict(round_window=[rnd, rnd], exposures=1))
    else:
        p = probe(run)
        exposures = Counter()
        positives = set()
        if metric == "empty_directives":
            req = run.table("directive-exposures")
            rows = req.require(
                "round seat eligible_sectors legal_candidates commandable_units enabled budget_fallback"
            )
            run.require_seal("directive-exposures")
            run.require_seal("probe/reviews")
            for r in rows:
                if (
                    r["seat"] == str(d["seat"])
                    and r["enabled"] == "1"
                    and r["budget_fallback"] == "0"
                    and all(
                        number(r, k, 0) > 0
                        for k in ("eligible_sectors", "legal_candidates", "commandable_units")
                    )
                ):
                    exposures[number(r, "round")] += number(r, "commandable_units")
            for r in run.table("probe/reviews").require("seat round chosen_target"):
                if r["seat"] == str(d["seat"]) and number(r, "chosen_target") >= 0:
                    positives.add(number(r, "round"))
            width = 3
        else:
            p.q.require("round seat attack_tiles lead_unit_id")
            run.require_seal("probe/opportunities")
            run.require_seal("probe/actions")
            run.require_seal("probe/settlements")
            for r in p.q.rows:
                if r.get("attack_tiles") and number(r, "lead_unit_id") > 0:
                    seat, rnd = number(r, "seat"), number(r, "round")
                    if (
                        number(run.snapshot("theater-metrics", seat, rnd, "active_wars"), "active_wars", 0)
                        > 0
                    ):
                        exposures[rnd] += 1
            for r in commands(run, None):
                if r["kind"] in ("attack", "steady_attack", "3", "10"):
                    a = p.commands.get((r["step"] + ".0",))
                    if not a or not p.accepted(a) or not p.post.get((a["step"], a["command_id"])):
                        raise Gap(f"probe/settlements.tsv unresolved attack at {r['_ref']}")
                    if p.post[a["step"], a["command_id"]]["applied"] == "1":
                        positives.add(number(r, "round"))
            width = 6
        for rnd in range(run.open, run.stop - width + 1):
            window = range(rnd, rnd + width)
            if all(exposures[t] and t not in positives for t in window):
                hits.append(
                    dict(round_window=[rnd, rnd + width - 1], exposures=sum(exposures[t] for t in window))
                )
    return mark(len(hits), warnings=hits)


def unique(rows, fields, name):
    keys = [tuple(r[k] for k in fields) for r in rows]
    if len(keys) != len(set(keys)):
        raise Gap(f"{name} duplicate {'/'.join(fields)}")
    return set(keys)


def auxiliary(metric, d, run, plan):
    k = d.get("category")
    if metric in ("alpha_rank", "hodge_nti"):
        from alpha_rank_dynamics import alpha_rank_multipop, hodge_non_transitivity_index

        t = run.table("payoffs")
        rows = t.require("strategy_i strategy_j row_score column_score")
        run.require_seal("payoffs")
        names = plan.get("strategies", [])
        pairs = unique(rows, ("strategy_i", "strategy_j"), t.name)
        if not names or pairs != {(i, j) for i in names for j in names}:
            raise Gap("payoffs.tsv lacks the full preregistered directed strategy graph")
        index = {(r["strategy_i"], r["strategy_j"]): r for r in rows}
        tensors = [
            [[float(index[i, j][key]) for j in names] for i in names] for key in ("row_score", "column_score")
        ]
        if metric == "alpha_rank":
            result = alpha_rank_multipop(tensors, plan.get("alpha", 10), plan.get("population_size", 50))
            return mark(result["n_eff"], matrix=tensors)
        matrix = [[x - y for x, y in zip(a, b)] for a, b in zip(*tensors)]
        if all(matrix[i][j] == matrix[j][i] for i in range(len(names)) for j in range(i)):
            raise Gap("payoffs.tsv antisymmetric strength is zero", "zero_skew")
        return mark(hodge_non_transitivity_index(matrix)["nti"], matrix=tensors)
    if metric in ("bd_sample_density", "bd_elite_coverage"):
        density = metric == "bd_sample_density"
        tab = "bd-attempts" if density else "bd-elites"
        rows = run.table(tab).require("bin attempt" if density else "bin elite")
        run.require_seal(tab)
        bins = plan.get("bins", [])
        if not bins or any(r["bin"] not in bins for r in rows):
            raise Gap(f"{tab}.tsv / analysis.plan common bin universe missing")
        if density:
            keys = unique(rows, ("attempt",), tab)
            if keys != {(str(i),) for i in run.config.get("attempt_ids", [])}:
                raise Gap("bd-attempts.tsv attempt roster incomplete")
            return ratio(
                sum(r["bin"] == k for r in rows), len(rows), histogram=dict(Counter(r["bin"] for r in rows))
            )
        if unique(rows, ("bin",), tab) != {(b,) for b in bins}:
            raise Gap("bd-elites.tsv requires explicit occupied/empty state for every bin")
        return ratio(sum(bool(r["elite"]) for r in rows), len(bins))
    if metric in ("river_pass_phase", "front_centroid_speed", "pace"):
        corridor = plan.get("corridors", {}).get(d.get("corridor"))
        if not corridor:
            raise Gap("analysis.plan missing frozen corridor/direction")
        rounds = [
            r
            for r in run.rounds
            if d.get("phase", "all") == "all"
            or d["phase"] == ("early" if r <= 10 else "middle" if r <= 25 else "late")
        ]
        if not rounds:
            raise Gap("phase outside observation horizon", "censored")
        if metric == "pace":
            changes = [e for e in path_events(run, None) if e[1] in corridor["tiles"] and e[4] in rounds]
            return ratio(len(changes), len(rounds))
        rows = run.table("front-samples").require("round country corridor edge projection reverse_strength")
        run.require_seal("front-samples")
        rows = [r for r in rows if r["country"] == str(d["seat"]) and r["corridor"] == d["corridor"]]
        unique(rows, ("round", "edge"), "front-samples")
        groups = defaultdict(list)
        for r in rows:
            groups[number(r, "round")].append(r)
        if any(r not in groups for r in rounds):
            raise Gap("front-samples.tsv missing world-round edge/no-contact frame")
        coords = {
            r: mean(float(x["projection"]) for x in groups[r] if x["edge"])
            for r in rounds
            if any(x["edge"] for x in groups[r])
        }
        diffs = [(r, coords[r] - coords[r - 1]) for r in rounds if r in coords and r - 1 in coords]
        if not diffs:
            raise Gap("front-samples.tsv no consecutive contact rounds", "no_opportunity")
        if metric == "front_centroid_speed":
            return mark(mean(v for _, v in diffs), contact_pairs=len(diffs))
        bounds = plan.get("phase_bins", {}).get(k)
        if not bounds:
            raise Gap("analysis.plan requires common signed displacement / reverse-strength bin edges")
        count = sum(
            bounds[0] <= v < bounds[1]
            and bounds[2] <= sum(float(x["reverse_strength"]) for x in groups[r]) < bounds[3]
            for r, v in diffs
        )
        return ratio(count, len(diffs))
    if metric == "cityless_fate":
        rows = run.table("cityless-episodes").require("episode unit_id country fate censored")
        run.require_seal("cityless-episodes")
        rows = [r for r in rows if r["country"] == str(d["seat"])]
        keys = unique(rows, ("episode", "unit_id"), "cityless-episodes")
        expected = run.config.get("cityless_at_risk", {}).get(str(d["seat"]))
        if expected is None or keys != {tuple(x) for x in expected}:
            raise Gap("cityless-episodes.tsv loss-time at-risk roster missing")
        return ratio(
            sum(r["fate"] == k for r in rows), len(rows), censored=sum(r["censored"] == "1" for r in rows)
        )
    if metric == "directive_oscillation_rate":
        rows = run.table("subfront-transitions").require(
            "transition seat member_jaccard anchor_distance mission_changed physical_target_changed"
        )
        run.require_seal("subfront-transitions")
        rows = [r for r in rows if r["seat"] == str(d["seat"])]
        unique(rows, ("transition",), "subfront-transitions")
        micro = [
            r for r in rows if float(r["member_jaccard"]) >= 0.8 and number(r, "anchor_distance", 0) <= 1
        ]
        return ratio(
            sum(r["mission_changed"] == "1" or r["physical_target_changed"] == "1" for r in micro), len(micro)
        )
    tab, stages = {
        "aid_conversion": ("aid-events", ("committed", "paid")),
        "expedition_arrival": ("expedition-events", ("departed", "arrived")),
        "amphibious_landing_rate": ("landing-events", ("legal_window", "landed")),
    }[metric]
    rows = run.table(tab).require("transaction seat stage round")
    run.require_seal(tab)
    rows = [r for r in rows if r["seat"] == str(d["seat"])]
    unique(rows, ("transaction", "stage"), tab)
    events = {stage: {r["transaction"] for r in rows if r["stage"] == stage} for stage in stages}
    base, end = (events[s] for s in stages)
    if not end <= base:
        raise Gap(f"{tab}.tsv unmatched settlement transaction")
    return ratio(len(end), len(base))
