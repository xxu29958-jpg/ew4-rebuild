"""V2 Observatory entry points. A manifest declares arms, planned pairs and analysis domains.

A pair has pair_id, seed, seat, baseline and candidate. Each side is null, a directory,
a v2 single/batch export, or {path, run_id, source_dir?, witness_dir?, ledger_sha256?}.
Paths are relative to the manifest. An optional evidence_dir stores content-addressed
coverage; without one the coverage ledger is a self-contained gzip data URI.
"""

from collections import Counter
import json
from pathlib import Path

from .observatory_v2_archives import discover, implicit
from .observatory_v2_probe import RETARGET, UNKNOWN
from .observatory_v2_render import SCHEMA_PATH, markdown, validate
from .observatory_v2_sources import Gap, canonical, digest, evidence, file_ref
from .observatory_v2_stats import contrasts, summary, wasserstein
from .observatory_v2_witness import (
    DEFS,
    DICTIONARY,
    TABLE,
    UNIT,
    check_dictionary,
    domains,
    from_entry,
    resolve,
)

SIDES = ("baseline", "candidate")
DEFAULT_PLAN = dict(
    checkpoints=[1, 2, 6, 12, 24, 36, 60, 120],
    bootstrap_seed=1805,
    bootstrap_reps=2000,
    breach_targets=[6797, 8314],
    sample_windows={
        "Ulm": {"tile": 6797, "seat": 0, "steps": [4, 7, 8, 9, 549, 551, 552, 554], "limit": 8},
        "Venice": {"tile": 8314, "seat": 2, "limit": 6},
    },
)
METHOD = dict(
    city_path="per_run_delta",
    doctrine_entropy="cohort_contrast",
    alpha_rank="cohort_contrast",
    hodge_nti="cohort_contrast",
    final_cities_w1="cohort_contrast",
    tactical_class_jsd="cohort_contrast",
)


def prepared(spec, base, seat):
    plan = {**DEFAULT_PLAN, **spec.get("analysis", {})}
    if plan["bootstrap_reps"] != 2000:
        raise ValueError("Observatory v2 uses 2000 seed-cluster replicates")
    check_dictionary(plan)
    out = resolve(base, spec["evidence_dir"]) if "evidence_dir" in spec else None
    pairs = []
    seen_ids, seen_keys = set(), set()
    for p in spec["pairs"]:
        if seat is not None and seat != p["seat"]:
            continue
        pair = {k: p[k] for k in ("pair_id", "seed", "seat")}
        errors = []
        if p["pair_id"] in seen_ids or (p["seed"], p["seat"]) in seen_keys or p.get("conflict"):
            errors.append(("duplicate", p.get("conflict", "duplicate planned pair_id or seat/seed")))
        seen_ids.add(p["pair_id"])
        seen_keys.add((p["seed"], p["seat"]))
        for side in SIDES:
            pair[side] = None
            entry = p.get(side)
            if entry is None:
                continue
            try:
                v = from_entry(entry, base, plan, out)
                b = v["identity"]
                observed_arm = v.get("producer_arm")
                if observed_arm and any(
                    observed_arm[k] != value for k, value in spec["arms"][side].items() if k != "id"
                ):
                    raise Gap(
                        f"{side} manifest build or treatment differs from source provenance",
                        "identity_conflict",
                    )
                if (b["seed"], b["seat"]) != (p["seed"], p["seat"]) or not b["initial"]:
                    raise Gap(
                        f"{side} initial checkpoint, seed or seat differs from plan", "identity_conflict"
                    )
                if isinstance(entry, dict) and entry.get("tuning", b["tuning"]) != b["tuning"]:
                    raise Gap(f"{side} experiment.tsv.tuning differs from declaration", "identity_conflict")
                pair[side] = v
            except FileNotFoundError:
                pass
            except (Gap, ValueError) as e:
                errors.append((getattr(e, "code", "identity_conflict"), str(e)))
        b, c = (pair[k] for k in SIDES)
        if b and c:
            if any(v["identity"][k] is None for v in (b, c) for k in ("budget", "advisor_seed")):
                errors.append(("identity_conflict", "missing paired advisor-seed or planning-budget witness"))
            immutable = set(b["identity"]) - {"tuning"}
            if any(b["identity"][k] != c["identity"].get(k) for k in immutable):
                errors.append(
                    ("identity_conflict", "initial state, controller, content, budget or window differs")
                )
            ba, ca = (spec["arms"][k] for k in SIDES)
            if ba["assets_sha256"] != ca["assets_sha256"] or ba["map_sha256"] != ca["map_sha256"]:
                errors.append(("identity_conflict", "input map/assets fingerprints differ"))
            if b["source_dir"] == c["source_dir"] or (
                b["identity"] == c["identity"]
                and ba["host_sha256"] == ca["host_sha256"]
                and b["checksums"].get("final.ew4save", {}).get("sha256")
                == c["checksums"].get("final.ew4save", {}).get("sha256")
            ):
                errors.append(("duplicate", "same recording/treatment on both sides"))
        pair["status"] = (
            "invalid_pairs"
            if errors
            else "identity_pairs"
            if b and c
            else "baseline_only"
            if b
            else "candidate_only"
            if c
            else "neither"
        )
        pair["errors"] = errors
        pairs.append(pair)
    if not pairs:
        raise ValueError("manifest contains no planned pairs for selected seat")
    return plan, pairs


def exposure(cells):
    known = [c for c in cells if c["value"] is not None]

    def count(key):
        return sum(c[key] for c in cells) if cells and all(c[key] is not None for c in cells) else None

    return dict(
        known_runs=len(known),
        opportunities=count("denominator"),
        successes=count("numerator"),
        censored=sum(
            c["support"].get("censored", 0) or int(any(r["code"] == "censored" for r in c["reasons"]))
            for c in cells
        ),
    )


def metric_row(pairs, index, metric, domain, method, category, pop, seat, plan, refs):
    chosen = [p for p in pairs if seat is None or p["seat"] == seat]
    matched = [p for p in chosen if p["status"] == "identity_pairs"]
    issues = Counter()
    cells = {side: [] for side in SIDES}
    complete = []
    warnings = []
    for p in chosen:
        for code, detail in p["errors"]:
            issues["pair", code, metric, detail] += 1
        if p["status"] == "invalid_pairs" and (
            pop != "all_declared" or any(code == "duplicate" for code, _ in p["errors"])
        ):
            continue
        for side in SIDES:
            v = p[side]
            if v is None:
                issues[side, "missing_ledger", metric, "planned run missing"] += 1
                continue
            cell = v["cells"][index]
            if cell["metric"] != metric or cell["domain"] != domain:
                raise ValueError("export and dictionary domain order differs")
            if pop == "all_declared" or p["status"] == "identity_pairs":
                cells[side].append(cell)
                for r in cell["reasons"]:
                    issues[side, r["code"], r.get("field", metric), r["detail"]] += 1
                if metric == UNIT[1] and cell["numerator"]:
                    issues[side, UNIT[1], metric, "verified decision-bound new contact"] += cell["numerator"]
                for hit in cell["support"].get("warnings", []):
                    warnings.append(
                        dict(severity="warning", code=metric, run_id=v["run_id"], evidence=refs, **hit)
                    )
        if p["status"] == "identity_pairs":
            a, b = (p[k]["cells"][index] for k in SIDES)
            if all(
                c["value"] is not None or metric == "doctrine_entropy" and c["support"].get("at_risk") == 0
                for c in (a, b)
            ):
                complete.append((p["seed"], p["seat"], a, b))
    reasons = [dict(side=k[0], code=k[1], field=k[2], detail=k[3], n=n) for k, n in sorted(issues.items())]
    clusters = len({x[0] for x in complete})
    support = dict(
        expected=len(chosen),
        matched=len(matched),
        usable_pairs=len(complete),
        seed_clusters=clusters,
        reasons=reasons,
        **{k: exposure(cells[k]) for k in SIDES},
    )
    sl = dict(
        scenario=next((p[k]["identity"]["scenario"] for p in chosen for k in SIDES if p[k]), "undeclared"),
        seat=seat,
        role="focal",
        corridor=None,
        phase="all",
        checkpoint=None,
        tau=None,
        bin=None,
        category=category,
        stage=None,
        intent=None,
        execution_bucket=None,
        selection_reason_code=None,
    )
    sl.update({k: v for k, v in domain.items() if k in sl})
    if "scope" in domain:
        sl["role"] = domain["scope"]
    if metric in UNIT:
        sl.update(stage="settlement_outcome" if metric == UNIT[-1] else "action_executed", intent="breach")
        if metric == UNIT[-1]:
            sl["execution_bucket"] = "compliant_fire"
        if metric in UNIT[1:3]:
            sl.update(execution_bucket=UNIT[1], selection_reason_code="new_contact_retarget")
    if metric in ("capture_conversion", "breach_capture_xcorr"):
        sl["stage"] = "settlement_outcome"
    notes = []
    if any(r["code"] == "unknown_reason" for r in reasons):
        notes.append(UNKNOWN)
    if sl["execution_bucket"] == UNIT[1]:
        notes.append(RETARGET)
    row = dict(
        panel=DEFS[metric]["panel"],
        metric=metric,
        unit=DEFS[metric]["unit"],
        slice=sl,
        population=pop,
        method=method,
        sources=refs,
        support=support,
        baseline=None,
        candidate=None,
        paired_delta=None,
        paired_distance=None,
        cohort_delta=None,
        w1=None,
        jsd_bits=None,
        ci_target=None,
        ci95=None,
        notes=notes,
    )
    for k in SIDES:
        values = [c["value"] for c in cells[k] if c["value"] is not None]
        if method not in ("cohort_contrast", "paired_distance") and metric != "doctrine_entropy":
            row[k] = summary(values)
    if method == "paired_distance" or category and category.startswith("within_"):
        row["unit"] = "normalized distance"
    if metric in UNIT:
        for k in SIDES:
            known = [c["support"]["buckets"] for c in cells[k] if "buckets" in c["support"]]
            if known:
                counts = sum((Counter(v) for v in known), Counter())
                notes.append(
                    f"{k} 已分类机会 F={counts['compliant_fire']} M={counts['compliant_maneuver']} "
                    f"G={counts['command_execution_gap']} R={counts['tactical_retarget_on_new_contact']} "
                    f"unknown={counts['unknown_reason']} ({len(known)} runs)"
                )
    if method == "descriptive" and metric != "doctrine_entropy":
        a, b = ([c["value"] for c in cells[k] if c["value"] is not None] for k in SIDES)
        row["w1"] = wasserstein(a, b)
    if method == "descriptive" and metric == "doctrine_entropy":
        from .io_and_identity import shannon_entropy_bits

        for k in SIDES:
            valid = [c["value"] for c in cells[k] if c["value"] is not None]
            observed = len(valid) + sum(c["support"].get("at_risk") == 0 for c in cells[k])
            if valid and observed == len(chosen):
                active = {
                    p["seed"]
                    for p in chosen
                    if p[k]
                    and p["status"] != "invalid_pairs"
                    and p[k]["cells"][index]["support"].get("at_risk") == 1
                }
                row[k] = dict(estimate=shannon_entropy_bits(Counter(valid)), seed_clusters=len(active))
    if method != "descriptive":
        if method == "cohort_contrast" and len(complete) != len(chosen):
            reasons.append(
                dict(
                    side="pair",
                    code="insufficient_pairs",
                    n=1,
                    field=metric,
                    detail="declared cohort incomplete",
                )
            )
        else:
            contrasts(row, metric, complete, plan)
        if complete and clusters < 2:
            reasons.append(
                dict(
                    side="pair",
                    code="insufficient_clusters",
                    n=1,
                    field=metric,
                    detail="one independent seed",
                )
            )
    return row, warnings


def compute(spec, base=Path("."), manifest_path=None, seat=None):
    base = Path(base)
    plan, pairs = prepared(spec, base, seat)
    out = resolve(base, spec["evidence_dir"]) if "evidence_dir" in spec else None
    manifest_ref = file_ref(manifest_path) if manifest_path else evidence("manifest", spec, out)
    plan_ref = evidence("analysis-plan", plan, out)
    ledger = evidence("coverage", dict(witness_version=TABLE["version"], pairs=pairs), out)
    # Inline coverage is already present once at the root. Refs remain resolvable in both modes.
    refs = [ledger] if out is not None else [{"path": "#/coverage/ledger/path", "sha256": ledger["sha256"]}]
    counts = Counter(p["status"] for p in pairs)
    coverage = dict(
        planned_pairs=len(pairs),
        seed_clusters=len({p["seed"] for p in pairs if p["status"] == "identity_pairs"}),
        ledger=ledger,
        **{
            k: counts[k]
            for k in ("identity_pairs", "baseline_only", "candidate_only", "neither", "invalid_pairs")
        },
    )
    rows, warnings = [], []
    seats = sorted({p["seat"] for p in pairs})
    for i, (metric, domain) in enumerate(domains(plan)):
        groups = seats if metric == "doctrine_entropy" or len(seats) == 1 else [None, *seats]
        for s in groups:
            variants = [(METHOD.get(metric, "per_run_delta"), domain.get("category"), "matched_only")]
            if metric == "city_path":
                for key in ("jaccard", "tile_owner_jaccard", "levenshtein"):
                    variants.extend(
                        [
                            ("paired_distance", key, "matched_only"),
                            ("cohort_contrast", "within_" + key, "matched_only"),
                        ]
                    )
            if metric not in ("final_cities_w1", "tactical_class_jsd"):
                variants.append(("descriptive", domain.get("category"), "all_declared"))
            for method, category, pop in variants:
                row, alerts = metric_row(pairs, i, metric, domain, method, category, pop, s, plan, refs)
                if (
                    metric == "directive_execution_compliance_rate"
                    and s == groups[0]
                    and (
                        pop == "matched_only"
                        if all(p["status"] == "identity_pairs" for p in pairs)
                        else pop == "all_declared"
                    )
                ):
                    samples = [
                        item
                        for p in pairs
                        if p["status"] != "invalid_pairs" and (s is None or p["seat"] == s)
                        for k in SIDES
                        if p[k]
                        for item in p[k]["samples"]
                    ]
                    row["opportunity_samples"] = [x["unit_opportunity"] for x in samples]
                    row["readouts"] = [x["readout"] for x in samples]
                rows.append(row)
                warnings.extend(alerts)
    extractor = Path(__file__).parent
    inputs = sorted(extractor.glob("observatory_v2*.py")) + [
        extractor / "settlement_witness.py",
        extractor / "io_and_identity.py",
        extractor / "experience.py",
        extractor / "combat_and_endgame.py",
        DICTIONARY,
        SCHEMA_PATH,
    ]
    code = digest(canonical({p.name: file_ref(p)["sha256"] for p in inputs}))
    return validate(
        dict(
            schema="ew4_telemetry_observatory_diff_v2",
            mode="non_blocking_distribution_telemetry",
            input_manifest=manifest_ref,
            **spec["arms"],
            analysis=dict(
                metric_dictionary=file_ref(DICTIONARY),
                witness_table=file_ref(DICTIONARY),
                extractor_sha256=code,
                plan=plan_ref,
                bootstrap_seed=plan["bootstrap_seed"],
                bootstrap_reps=2000,
                quantile="linear_n_minus_1",
            ),
            hard_receipt=spec.get("hard_receipt"),
            coverage=coverage,
            rows=rows,
            warnings=list({canonical(w): w for w in warnings}.values()),
        )
    )


def cli(args, parser):
    path = args.batch_metrics
    spec = json.loads(path.read_text(encoding="utf-8-sig")) if path else {}
    base = path.resolve().parent if path else Path.cwd()
    if args.observatory_diff or args.candidate_dirs:
        if not args.observatory_diff or not args.candidate_dirs:
            parser.error("v2 directory comparison requires both arms")
        if not spec:
            spec = implicit(args.observatory_diff, args.candidate_dirs)
        else:
            for side, paths in zip(SIDES, (args.observatory_diff, args.candidate_dirs)):
                declared = {
                    resolve(base, e["path"] if isinstance(e, dict) else e)
                    for p in spec["pairs"]
                    if (e := p.get(side)) is not None
                }
                if declared != {Path(v).resolve() for v in paths}:
                    parser.error(f"{side} directories differ from cohort manifest")
    if "pairs" in spec:
        report = compute(spec, base, path, args.seat)
        return (
            markdown(report)
            if args.format == "markdown"
            else json.dumps(report, ensure_ascii=False, indent=2, allow_nan=False) + "\n"
        )
    if args.format == "markdown":
        parser.error("Markdown rendering requires a paired v2 report")
    plan = {**DEFAULT_PLAN, **spec.get("analysis", {})}
    out = resolve(base, spec["evidence_dir"]) if "evidence_dir" in spec else None
    if "experience_runs" in spec:
        result = {
            "schema": "ew4_observatory_batch_v2",
            "experience_runs": [from_entry(e, base, plan, out) for e in spec["experience_runs"]],
        }
        if (requested := args.seat if args.seat is not None else spec.get("seat")) is not None and any(
            r["identity"]["seat"] != requested for r in result["experience_runs"]
        ):
            parser.error("seat conflicts with batch source")
    elif args.observation:
        try:
            _, entry = discover(args.observation)
        except Gap:
            entry = {"path": str(args.observation.resolve())}
        result = from_entry(entry, base, plan, out)
        if args.seat is not None and result["identity"]["seat"] != args.seat:
            parser.error("seat conflicts with single source")
    else:
        parser.error("v2 requires a comparison, paired manifest, experience_runs or a single source")
    return json.dumps(result, ensure_ascii=False, indent=2, allow_nan=False) + "\n"
