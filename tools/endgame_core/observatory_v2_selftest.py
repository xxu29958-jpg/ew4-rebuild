"""Small, independent Stage 4 fixtures. A shot's pre-RNG verdict survives removal of IV."""

import csv
from pathlib import Path
from tempfile import TemporaryDirectory

from .observatory_v2_sources import Run, canonical, digest, file_ref
from .observatory_v2_witness import single

PLAN = dict(
    checkpoints=[1, 2, 6],
    breach_targets=[6797],
    corridors={"Ulm": {"tiles": [6797], "enemies": {"0": [1]}}},
    sample_windows={"Ulm": {"tile": 6797, "seat": 0, "limit": 12}},
)


def write_rows(path, rows, fields=None):
    with path.open("w", encoding="utf-8", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=fields or list(rows[0]), delimiter="\t", lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def fixture(folder, seed=1805, mask="control"):
    folder.mkdir(parents=True, exist_ok=True)
    probe_dir = folder / "probe"
    probe_dir.mkdir()
    (folder / "initial.ew4save").write_bytes(f"EW4SYNTH:{seed}:0".encode())
    (folder / "final.ew4save").write_bytes(b"EW4SYNTH")
    (folder / "steps.txt").write_text("60\n", encoding="ascii")
    write_rows(
        folder / "experiment.tsv",
        [
            dict(
                scenario="world1805-theater.btl",
                seat=0,
                seed=seed,
                player_policy="enhanced",
                enemy_policy="enhanced",
                domination=1,
                steady=1,
                observation_rounds=6,
                content="synth",
                tuning=mask,
            )
        ],
    )
    rounds = []
    theater = []
    turns = []
    timing = []
    commands = []
    qs = []
    acts = []
    posts = []
    for rnd in range(1, 8):
        for seat in (0, 1):
            rounds.append(
                dict(
                    round=rnd,
                    seat=seat,
                    cities=5,
                    units=4,
                    defeated=0,
                    city_gains=0,
                    city_losses=0,
                    strength=100 + rnd * (seat + 1),
                    kills=0,
                    units_removed=0,
                    units_created=0,
                    mission=0,
                )
            )
            theater.append(
                dict(
                    round=rnd,
                    seat=seat,
                    doctrine="advance" if seat == 0 else "defend",
                    assigned_reserves=2,
                    player_sector_units=4 if seat == 0 else 0,
                    delegated_units=0,
                    active_wars=1,
                )
            )
        if rnd > 6:
            break
        start = (rnd - 1) * 10
        turns.extend(
            [
                dict(round=rnd, country=0, first_step=start, next_step=start + 8),
                dict(round=rnd, country=1, first_step=start + 8, next_step=start + 10),
            ]
        )
        timing.append(
            dict(
                round=rnd,
                planning_ticks=1,
                settlements=1,
                planning_p95_us=1,
                settle_p95_us=1,
                elapsed_ms=20 if rnd == 3 else 2,
            )
        )
        if rnd == 1:
            for i, (kind, to, code, delta) in enumerate(
                (
                    ("attack", 6797, "directive_target_engaged", "verified_no_delta"),
                    ("attack", 6797, "directive_target_engaged", "verified_no_delta"),
                    ("move", 6796, "directive_approach_maneuver", "verified_no_delta"),
                    ("attack", 6800, "budget_or_solver_fallback", "verified_no_delta"),
                    ("attack", 6800, "new_contact_retarget", "new_enemy_contact"),
                ),
                1,
            ):
                src = 6500 + i
                moves, attacks = ("6796", "") if i == 3 else ("", "6797,6800")
                qs.append(
                    dict(
                        step=i,
                        round=rnd,
                        seat=0,
                        ordinal=0,
                        order_source="joint_tree",
                        sector=6,
                        mission=0,
                        target_tile=6797,
                        directive_id="alpha",
                        directive_revision=1,
                        intent="breach",
                        validity_ref="review#1",
                        constraints_ref="review#1",
                        chosen_lead_tile=src,
                        lead_unit_id=i,
                        planner_owner="oep_tactics",
                        legal_action_count=2 if i == 3 else 3,
                        wait=1,
                        move_tiles=moves,
                        attack_tiles=attacks,
                        eligible_firing_positions="6796",
                        selection_reason_code=code,
                        trigger_intel_delta=delta,
                        observer=0,
                        learned_at_ref=f"probe/contacts.tsv#L{i + 2}",
                        before_ref="probe/contacts.tsv#L2",
                        after_ref=f"probe/contacts.tsv#L{i + 2}",
                        decision_branch_ref=f"probe/opportunities.tsv#L{i + 1}",
                        exceptions_closed=1,
                        committed=1,
                        disposition="advisor_accepted",
                    )
                )
                commands.append(
                    dict(
                        step=i,
                        round=rnd,
                        seat=0,
                        kind=kind,
                        source=src,
                        target=to,
                        delegated=0,
                        unit_cat="art",
                        tactical_class="siege_breach",
                        context_flags="fortified_target",
                    )
                )
                acts.append(
                    dict(
                        step=i,
                        command_id=f"{i}.0",
                        round=rnd,
                        seat=0,
                        plan_step=i,
                        ordinal=0,
                        kind=kind,
                        actor_unit_id=i,
                        from_tile=src,
                        to_tile=to,
                        target_unit_id=20,
                        defender_hp_before=100,
                        city_durability_before=100,
                        city_level_before=3,
                        inst_present_before=0,
                        inst_durability_before=-1,
                        tile_owner_before=1,
                    )
                )
                damage = 25 if i == 2 else 0
                posts.append(
                    dict(
                        step=i,
                        command_id=f"{i}.0",
                        applied=1,
                        defender_hp_after=100 - damage,
                        hp_delta=-damage,
                        counterattack_hp_loss=0,
                        defender_cleared=0,
                        city_durability_after=100 - damage,
                        city_level_after=3,
                        inst_present_after=0,
                        inst_durability_after=-1,
                        tile_captured=0,
                    )
                )
        for seat, step in ((0, start + 8), (1, start + 10)):
            commands.append(
                dict(
                    step=step,
                    round=rnd,
                    seat=seat,
                    kind="end",
                    source=-1,
                    target=-1,
                    delegated=seat,
                    unit_cat="none",
                    tactical_class="none",
                    context_flags="",
                )
            )
    for name, rows in (
        ("rounds", rounds),
        ("theater-metrics", theater),
        ("country-turns", turns),
        ("timing", timing),
        ("commands", commands),
        ("probe/opportunities", qs),
        ("probe/actions", acts),
        ("probe/settlements", posts),
    ):
        write_rows(folder / (name + ".tsv"), rows)
    write_rows(folder / "cities.tsv", [], "round step tile previous_seat new_seat".split())
    write_rows(
        probe_dir / "contacts.tsv",
        [
            dict(
                step=i,
                seat=0,
                contact_ids="20,21" if i == 5 else "20",
                intel_state_hash="changed" if i == 5 else "original",
            )
            for i in range(6)
        ],
    )
    write_rows(probe_dir / "reviews.tsv", [], "step round seat candidate sector chosen_target".split())
    write_rows(probe_dir / "front-intel.tsv", [], "step round seat mission tile".split())
    write_rows(
        probe_dir / "operators.tsv",
        [dict(step=q["step"], round=1, seat=0, event="effective_mask", value=0) for q in qs],
    )
    from .observatory_v2_metrics import command_signature

    cfg = dict(
        path=str(folder),
        roster=[0, 1],
        load_id="fixture",
        command_domains={},
        tuning=mask,
        run_id=folder.name,
        advisor_seed=seed,
        advisor_seed_source="fixture",
        budget="fixture",
    )
    run = Run(folder, cfg)
    for s in cfg["roster"]:
        cfg["command_domains"][str(s)] = command_signature(
            [r for r in run.table("commands").rows if r["seat"] == str(s)]
        )
    cfg["ledger_sha256"] = {
        p.relative_to(folder).as_posix(): file_ref(p)["sha256"] for p in folder.rglob("*.tsv")
    }
    fingerprint = digest(canonical({"synthetic_producer": 1}))
    arm = dict(
        id=mask,
        mask=mask,
        code_commit="1" * 40,
        source_tree_sha256=fingerprint,
        host_sha256=fingerprint,
        map_sha256=fingerprint,
        assets_sha256=fingerprint,
        config_sha256=digest(canonical(mask)),
    )
    sidecar = dict(arm=arm, run=cfg)
    (folder / "observatory-run.json").write_bytes(canonical(sidecar))
    return cfg, arm


def cell(export, metric, **fields):
    return next(
        c
        for c in export["cells"]
        if c["metric"] == metric and all(c["domain"].get(k) == v for k, v in fields.items())
    )


def run_v2_tests():
    from .observatory_v2 import compute
    from .observatory_v2_render import markdown, validate
    from .observatory_v2_stats import quantile, wasserstein
    from .observatory_v2_probe import F, M, G, R, RETARGET
    from copy import deepcopy

    assert quantile([1, 2, 3, 4], 0.5) == 2.5 and wasserstein([0, 2], [1]) == 1
    with TemporaryDirectory(prefix="ew4-observatory-v2-") as tmp:
        root = Path(tmp)
        (base, barm), (cand, carm) = (fixture(root / k, mask=k) for k in ("base", "candidate"))
        raw = single(Run(root / "base", base), PLAN)
        iii = cell(raw, "directive_execution_compliance_rate")
        iv = cell(raw, "breach_effect_given_executed_fire")
        assert (iii["numerator"], iii["denominator"], iv["numerator"], iv["denominator"]) == (3, 4, 1, 2)
        assert iii["support"]["buckets"] == {F: 2, M: 1, G: 1, R: 1}
        rr = cell(raw, "tactical_retarget_on_new_contact")
        assert (rr["numerator"], rr["denominator"]) == (1, 5)
        import base64
        import gzip
        import json

        native_blob = base64.b64decode(raw["unit_opportunities"]["file"]["path"].split(",", 1)[1])
        assert digest(native_blob) == raw["unit_opportunities"]["file"]["sha256"]
        full = [json.loads(line) for line in gzip.decompress(native_blob).splitlines()]
        assert {r["unit_opportunity"]["step"] for r in full if r["record"] == "unit_opportunity"} == set(
            range(1, 6)
        )
        sample = raw["samples"][0]
        assert sample["readout"]["action_executed"] == F and sample["readout"]["settlement_outcome"] == dict(
            fort_durability_delta=0, hp_delta=0, breach_effect=False
        )
        assert RETARGET in raw["samples"][4]["readout"]["notes"]
        spec = dict(
            arms=dict(baseline=barm, candidate=carm),
            analysis=PLAN,
            pairs=[dict(pair_id="same-opening", seed=1805, seat=0, baseline=base, candidate=cand)],
        )
        typed = compute(spec, root)
        assert "compliant_fire" in markdown(typed) and typed["coverage"]["identity_pairs"] == 1
        row = next(r for r in typed["rows"] if r["metric"] == "directive_execution_compliance_rate")
        assert (
            row["paired_delta"]["mean"] == 0 and row["paired_delta"]["stdev"] is None and row["ci95"] is None
        )
        tests = [
            lambda v: v["coverage"].update(planned_pairs=9),
            lambda v: v["rows"][0]["support"].update(usable_pairs=2),
            lambda v: v["rows"][0].update(w1=float("nan")),
            lambda v: v["rows"][0]["baseline"].update(stdev=0),
            lambda v: v["rows"][0].update(ci_target="mean_delta", ci95=[1, -1]),
            lambda v: v["rows"][0].update(method="descriptive", population="all_declared"),
            lambda v: next(r for r in v["rows"] if r["metric"] == "directive_execution_compliance_rate")[
                "slice"
            ].update(stage="settlement_outcome"),
            lambda v: next(r for r in v["rows"] if r.get("opportunity_samples"))["opportunity_samples"][0][
                "action_executed"
            ].update(legal_pre_rng=False),
            lambda v: next(r for r in v["rows"] if r.get("readouts"))["readouts"][4].update(notes=[]),
        ]
        for mutate in tests:
            invalid = deepcopy(typed)
            mutate(invalid)
            try:
                validate(invalid)
            except ValueError:
                continue
            raise AssertionError("invalid Draft 2020-12/semantic instance accepted")
        (root / "base/probe/settlements.tsv").write_text("step\tcommand_id\n", encoding="utf8")
        damaged = single(Run(root / "base", base), PLAN)
        assert (
            cell(damaged, "directive_execution_compliance_rate") == iii
            and cell(damaged, "breach_effect_given_executed_fire")["value"] is None
        )
        from .observatory_v2_scenarios import exercise

        exercise(root)
    print(
        "[PASS] Observatory v2 schema, pair coverage, I-IV, zero fire, maneuver, retarget and missing post-state"
    )
