"""One versioned witness table for native reads, exports and source re-verification."""

import json
from pathlib import Path

from . import observatory_v2_metrics as metrics
from .observatory_v2_auxiliary import auxiliary, sentinel
from .observatory_v2_probe import probe
from .observatory_v2_sources import Gap, Run, digest, file_ref, missing
from .observatory_v2_unit_ledger import ledger as unit_ledger, native_fields

DICTIONARY = Path(__file__).with_name("observatory_v2_dictionary.json")
TABLE = json.loads(DICTIONARY.read_bytes())
DEFS = TABLE["metrics"]
LEGACY = (
    "final_cities",
    "seat_city_gains",
    "seat_city_losses",
    "tactical_entropy",
    "ludii_drama",
    "swing_volatility",
    "surge_territorial_coupling",
    "decisive_breakthrough_rate",
    "all_belligerent_idle_ratio",
    "delegation_offload_ratio",
    "human_apt_median",
    "high_leverage_decision_ratio",
)
UNIT = (
    "directive_execution_compliance_rate",
    "tactical_retarget_on_new_contact",
    "retarget_count",
    "breach_effect_given_executed_fire",
)
WARNINGS = ("no_global_combat", "round_time_spike", "empty_directives")
AUX = (
    "river_pass_phase",
    "front_centroid_speed",
    "pace",
    "cityless_fate",
    "alpha_rank",
    "hodge_nti",
    "bd_sample_density",
    "bd_elite_coverage",
    "directive_oscillation_rate",
    "aid_conversion",
    "expedition_arrival",
    "amphibious_landing_rate",
)


def units(metric, d, run, plan):
    return probe(run).metrics(metric, d, plan)


def distribution(metric, d, run, plan):
    if metric == "final_cities_w1":
        return metrics.city("final_cities", d, run, plan)
    return metrics.legacy("tactical_entropy", d, run, plan)


PRODUCERS = {
    k: fn
    for fn, ks in [
        (
            metrics.city,
            (
                "city_path",
                "final_cities",
                "seat_city_gains",
                "seat_city_losses",
                "decisive_breakthrough_rate",
            ),
        ),
        (metrics.snapshot, ("doctrine_entropy", "assigned_reserves")),
        (distribution, ("final_cities_w1", "tactical_class_jsd")),
        (metrics.workload, ("human_apt_median", "high_leverage_decision_ratio", "delegation_offload_ratio")),
        (
            metrics.legacy,
            (
                "tactical_entropy",
                "swing_volatility",
                "ludii_drama",
                "all_belligerent_idle_ratio",
                "surge_territorial_coupling",
            ),
        ),
        (metrics.breach_series, ("breach_capture_xcorr", "capture_conversion")),
        (units, UNIT),
        (metrics.surge, ("u_arrived_per_chosen", "u_arrived_per_opportunity")),
        (sentinel, WARNINGS),
        (auxiliary, AUX),
    ]
    for k in ks
}


def domains(plan):
    for metric in LEGACY:
        yield metric, {}
    for scope in ("focal", "global"):
        yield "city_path", dict(scope=scope)
    for cp in plan.get("checkpoints", [1, 2, 6, 12, 24, 36, 60, 120]):
        yield "doctrine_entropy", dict(checkpoint=cp)
    yield "assigned_reserves", dict(checkpoint=plan.get("reserve_checkpoint", 2))
    for metric in (
        "final_cities_w1",
        "tactical_class_jsd",
        *UNIT,
        "u_arrived_per_chosen",
        "u_arrived_per_opportunity",
        *WARNINGS,
    ):
        yield metric, {}
    for corridor in plan.get("corridors", {}) or [None]:
        for tau in range(4):
            yield "breach_capture_xcorr", dict(corridor=corridor, tau=tau)
        yield "capture_conversion", dict(corridor=corridor)
        for phase in ("early", "middle", "late"):
            for metric in ("front_centroid_speed", "pace"):
                yield metric, dict(corridor=corridor, phase=phase)
        for cat in plan.get("phase_bins", {}) or [None]:
            yield "river_pass_phase", dict(corridor=corridor, category=cat)
    for cat in plan.get("bins", []) or [None]:
        yield "bd_sample_density", dict(category=cat)
    for cat in plan.get("fates", ["restored", "combat", "starvation", "unknown"]):
        yield "cityless_fate", dict(category=cat)
    for metric in (
        "alpha_rank",
        "hodge_nti",
        "bd_elite_coverage",
        "directive_oscillation_rate",
        "aid_conversion",
        "expedition_arrival",
        "amphibious_landing_rate",
    ):
        yield metric, {}


def check_dictionary(plan):
    produced, exported, documented = set(PRODUCERS), {m for m, _ in domains(plan)}, set(DEFS)
    if not produced == exported == documented:
        raise ValueError(
            f"metric ID mismatch: producers={produced ^ documented}, exporters={exported ^ documented}"
        )
    for key, fn in PRODUCERS.items():
        record = DEFS[key]
        if (
            fn.__name__ != {"unit": "units"}.get(record["evaluator"], record["evaluator"])
            or not record["required_ledgers"]
        ):
            raise ValueError(f"witness predicate for {key} disagrees with the dictionary")


def witness(metric_id, domain, sources, manifest):
    """Evaluate only the declared metric's seat/window on independently bound raw ledgers."""
    if metric_id not in DEFS:
        raise KeyError(metric_id)
    run = sources
    d = {"seat": run.seat, **domain}
    try:
        if metric_id in (
            *UNIT,
            "u_arrived_per_chosen",
            "u_arrived_per_opportunity",
            "no_global_combat",
            "empty_directives",
            "breach_capture_xcorr",
            "capture_conversion",
        ):
            need = (
                "probe/actions"
                if metric_id in ("breach_capture_xcorr", "capture_conversion")
                else "probe/operators"
                if metric_id.startswith("u_arrived")
                else "probe/opportunities"
            )
            run.table(need).require("step")
        result = PRODUCERS[metric_id](metric_id, d, run, manifest)
    except Gap as exc:
        result = missing(str(exc), exc.code)
    except (ValueError, KeyError, TypeError) as exc:
        deps = ", ".join(DEFS[metric_id]["required_ledgers"])
        result = missing(f"{deps}: invalid or missing field for seat={d['seat']} ({exc})")
    if metric_id in UNIT and not run.table("probe/opportunities").columns:
        for f in ("legal_action_count", "planner_owner", "trigger_intel_delta"):
            result["reasons"].append(
                dict(
                    code="unknown_reason",
                    field="selection_rationale." + f,
                    detail=f"probe/opportunities.tsv.{f} absent for seat={d['seat']}",
                )
            )
    return result


def samples(run, plan):
    if not run.table("probe/opportunities").columns:
        return []
    p = probe(run)
    result = []
    # The cap only controls row projection. Metric evaluation sees every opportunity.
    for name, spec in plan.get(
        "sample_windows", {"Ulm": {"tile": 6797, "seat": 0}, "Venice": {"tile": 8314, "seat": 2}}
    ).items():
        tile, seat = spec["tile"], spec.get("seat", run.seat)
        limit = spec.get("limit", 4)
        selected = []
        for d, read, _ in p.units(seat, plan):
            a = d["action_executed"] or {}
            if tile not in (d["order_received"]["target_tile"], a.get("to_tile")):
                continue
            if spec.get("steps") and d["step"] not in spec["steps"]:
                continue
            if a.get("kind") not in ("attack", "move", "wait"):
                continue
            key = (str(d["step"]), str(d["round"]), str(d["country"]), str(d["ordinal"]))
            q = p.qindex[key]
            selected.append(
                dict(
                    window=name,
                    unit_opportunity=d,
                    readout=read,
                    native=native_fields(d, q),
                )
            )
            if len(selected) >= limit:
                break
        result.extend(selected)
    return result


def single(run, plan, evidence_dir=None):
    check_dictionary(plan)
    cells = [dict(metric=m, domain=d, **witness(m, d, run, plan)) for m, d in domains(plan)]
    sample = samples(run, plan)
    refs = {k: dict(path=str(t.path), sha256=t.sha) for k, t in run.tables.items() if t.sha}
    for k in ("initial.ew4save", "final.ew4save", "steps.txt"):
        if (run.folder / k).is_file():
            refs[k] = file_ref(run.folder / k)
    seeds = dict(
        campaign_seed=run.seed,
        campaign_source="experiment.tsv and initial.ew4save",
        advisor_seed=run.binding["advisor_seed"],
        advisor_source=run.config.get(
            "advisor_seed_source", "experiment.tsv" if "advisor_seed" in run.exp else None
        ),
        initial_state_ref=refs.get("initial.ew4save"),
    )
    rng = run.folder / "rng.tsv"
    if rng.is_file():
        import csv

        with rng.open(encoding="utf-8-sig", newline="") as stream:
            initial = next(csv.DictReader(stream, delimiter="\t"), {})
        if initial.get("step") == "0":
            seeds["initial_streams"] = initial
            refs["rng.tsv"] = file_ref(rng)
    return dict(
        seeds=seeds,
        provenance_receipt=run.config.get("provenance_receipt"),
        schema="ew4_observatory_single_v2",
        witness_version=TABLE["version"],
        run_id=run.id,
        source_dir=str(run.folder),
        identity=run.binding,
        checksums=refs,
        cells=cells,
        samples=sample,
        unit_opportunities=unit_ledger(run, plan, evidence_dir),
        declaration={
            k: run.config[k]
            for k in (
                "ledger_sha256",
                "domain_sha256",
                "command_domains",
                "roster",
                "budget",
                "role",
                "load_id",
                "operator_counts",
                "attempt_ids",
                "cityless_at_risk",
                "advisor_seed",
                "advisor_seed_source",
            )
            if k in run.config
        },
    )


def resolve(base, value):
    return (Path(base) / value).resolve()


def load_export(path, config, base):
    data = json.loads(path.read_bytes())
    if "experience_runs" in data:
        entries = data["experience_runs"]
        key = config.get("run_id")
        if key is not None:
            entries = [v for v in entries if v.get("run_id", Path(v.get("observation_dir", "")).name) == key]
        if len(entries) != 1:
            raise Gap(f"{path} requires a unique batch run_id", "identity_conflict")
        data = entries[0]
    if data.get("schema") != "ew4_observatory_single_v2":
        if not data.get("observation_dir"):
            raise Gap(f"{path} lacks source recording reference", "identity_conflict")
        original = resolve(path.parent, data["observation_dir"])
        folder = resolve(base, config["source_dir"]) if "source_dir" in config else original
        ref = data.get("committed_horizon", {}).get("experiment_sha256")
        if (
            not ref
            or not (folder / "experiment.tsv").is_file()
            or file_ref(folder / "experiment.tsv")["sha256"] != ref
        ):
            raise Gap(f"{path} historical export lacks matching experiment.tsv identity", "identity_conflict")
        if folder != original and (
            not data.get("rounds_sha256")
            or file_ref(folder / "rounds.tsv")["sha256"] != data["rounds_sha256"]
        ):
            raise Gap(
                f"{path} cannot bind relocated historical export to its country frames", "identity_conflict"
            )
        return data, folder
    if not data.get("identity", {}).get("initial"):
        raise Gap(f"{path} lacks v2 bound run identity", "identity_conflict")
    folder = (
        resolve(base, config["source_dir"])
        if "source_dir" in config
        else resolve(path.parent, data["source_dir"])
    )
    return data, folder


def compatible_fragment(fragment, complete, tsv):
    if complete.startswith(fragment):
        return True
    if not tsv:
        return False
    present, expected = fragment.splitlines(keepends=True), complete.splitlines(keepends=True)
    if not present or not expected or present[0] != expected[0]:
        return False
    stream = iter(expected[1:])
    for row in present[1:]:
        if not any(
            original == row or not row.endswith(b"\n") and original.startswith(row) for original in stream
        ):
            return False
    return True


def from_entry(entry, base, plan, evidence_dir=None):
    """Exports carry references. Recompute from the selected source; never trust a cached scalar."""
    cfg = dict(entry) if isinstance(entry, dict) else dict(path=str(entry))
    path = resolve(base, cfg["path"] if "path" in cfg else cfg["dir"])
    data = None
    if path.is_file():
        data, path = load_export(path, cfg, base)
        cfg = {**data.get("declaration", {}), **cfg}
    if not path.is_dir():
        raise FileNotFoundError(path)
    from .observatory_v2_archives import discover

    arm = None
    try:
        arm, discovered = discover(path)
        cfg = {**discovered, **cfg}
    except Gap as exc:
        if exc.code == "identity_conflict":
            raise
    run = Run(path, cfg)
    for label in ("initial.ew4save", "final.ew4save"):
        expected = cfg.get("ledger_sha256", {}).get(label)
        if expected and (path / label).is_file() and file_ref(path / label)["sha256"] != expected:
            raise Gap(f"{label} conflicts with source receipt", "identity_conflict")
    if "seat" in cfg and cfg["seat"] != run.seat:
        raise Gap("entry seat disagrees with source recording", "identity_conflict")
    if data and "identity" not in data:
        if data.get("seat") != run.seat or data.get("scenario") != run.exp["scenario"]:
            raise Gap("historical export scenario or seat conflict", "identity_conflict")
        return single(run, plan, evidence_dir)
    if (
        data
        and run.identity.get("_final_save")
        and data.get("checksums", {}).get("final.ew4save")
        and (file_ref(path / "final.ew4save")["sha256"] != data["checksums"]["final.ew4save"]["sha256"])
    ):
        raise Gap("frozen export final checkpoint differs from source recording", "identity_conflict")
    if data and (run.binding != data["identity"] or ("run_id" in cfg and data["run_id"] != cfg["run_id"])):
        raise Gap(f"frozen export / source identity conflict in {path}", "identity_conflict")
    if data:
        run.id = data["run_id"]
    native = single(run, plan, evidence_dir)
    native["producer_arm"] = arm
    alt = cfg.get("witness_dir")
    if data and alt:
        # An independent complete physical witness is admissible only when the complete
        # ledger bytes match the archive and any surviving transfer bytes are compatible.
        other = Run(resolve(base, alt), cfg)
        if other.binding != run.binding:
            raise Gap("alternate witness initial state or treatment differs", "identity_conflict")
        alt_result = single(other, plan, evidence_dir)
        for name, ref in data["checksums"].items():
            if alt_result["checksums"].get(name, {}).get("sha256") != ref["sha256"]:
                raise Gap(f"alternate {name} inconsistent with archived bytes", "identity_conflict")
            original = path / name
            if original.is_file() and digest(original.read_bytes()) != ref["sha256"]:
                prefix = original.read_bytes()
                if not compatible_fragment(prefix, (other.folder / name).read_bytes(), name.endswith(".tsv")):
                    raise Gap(f"alternate {name} conflicts with source rows", "identity_conflict")
        for i, c in enumerate(native["cells"]):
            if c["value"] is None and alt_result["cells"][i]["value"] is not None:
                native["cells"][i] = alt_result["cells"][i]
                native["cells"][i]["support"]["witness_dir"] = str(other.folder)
        native["alternate_checksums"] = alt_result["checksums"]
    return native
