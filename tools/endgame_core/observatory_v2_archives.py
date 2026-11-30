"""Resolve provenance for the two existing frozen recording layouts or a portable run sidecar."""

import json
from functools import lru_cache
from pathlib import Path
import subprocess

from .io_and_identity import records
from .observatory_v2_sources import Gap, canonical, digest, file_ref

ROOT = Path(__file__).resolve().parents[2]
HISTORICAL_HOST = "5c3411c504ec29d6f1d5c32ba13f06186eaa35fc0b43512fe099b3a414801981"
HISTORICAL_COMMIT = "2a4c9194eedcd65cb71652c3d87d903a5a206b9d"
STAGE0B_COMMIT = "2dd1a0433b07414fc070bb59fa199369a846fb55"


@lru_cache(maxsize=16)
def tree_hash(commit):
    listing = subprocess.check_output(
        [
            "git",
            "-C",
            str(ROOT),
            "ls-tree",
            "-r",
            commit,
            "--",
            "src",
            "android",
            "tools",
            "cmake",
            "CMakeLists.txt",
        ]
    )
    return digest(listing)


@lru_cache(maxsize=8)
def read(path):
    return json.loads(path.read_bytes())


def discover(folder):
    folder = Path(folder).resolve()
    sidecar = folder / "observatory-run.json"
    if sidecar.is_file():
        meta = read(sidecar)
        return meta["arm"], {**meta.get("run", {}), "path": str(folder)}
    exp = next(records(folder / "experiment.tsv"), {})
    probe = folder.parent.parent.parent / "stage0b_verification_summary.json"
    config = dict(path=str(folder))
    if folder.name in ("on", "off") and probe.is_file():
        receipt = read(probe)
        case = receipt["runs"][folder.parent.name]
        archive = Path(receipt["paired_root"])
        job = next(
            j
            for j in receipt["full_runs"]["jobs"]
            if j["run"] == folder.parent.name and j["probes"] == folder.name
        )
        if Path(job["command"][4]).resolve() != folder:
            raise Gap("Stage 0b execution receipt points at a different recording", "identity_conflict")
        config["run_id"] = folder.parent.name + "-" + folder.name
        config["ledger_sha256"] = {k: v[folder.name] for k, v in case["core_files"].items()}
        if folder.name == "on":
            config["ledger_sha256"].update({"probe/" + k: v for k, v in case["probe_file_sha256"].items()})
        host = receipt["binary_sha256"]
        commit = STAGE0B_COMMIT
        config["provenance_receipt"] = str(probe)
    elif (
        folder.name in ("00", "01", "10", "11")
        and (folder.parents[2] / "stage3_gu_verification_summary.json").is_file()
    ):
        receipt_path = folder.parents[2] / "stage3_gu_verification_summary.json"
        stage3 = read(receipt_path)
        smoke = stage3["smoke"]
        if Path(smoke["raw"]).resolve().parent != folder.parent:
            raise Gap("unqualified Stage 3 smoke directory; provide its run manifest")
        counts = read(Path(smoke["raw"]))["arms"][folder.name]
        if counts["mask"] != folder.name or counts["seat"] != int(exp["seat"]):
            raise Gap("operator receipt treatment/seat mismatch", "identity_conflict")
        assets = Path(stage3["build"]["stage0b_fixture_entries"]["EW4_STAGE0B_ASSETS"])
        archive = assets.parent.parent
        host, commit = smoke["executable_sha256"], "875b9cccaf2f1c2062b852f3f0ef44a6dfa79461"
        config.update(
            run_id=folder.parent.name + "-" + folder.name,
            operator_counts=counts["operator_counts"],
            provenance_receipt=str(receipt_path),
        )
    elif folder.parent.name in ("runs", "trace-runs") and (folder.parent.parent / "plan.json").is_file():
        archive = folder.parent.parent
        host = read(archive / "plan.json")["host_sha256"]
        if host != HISTORICAL_HOST:
            raise Gap("unrecognized producer; provide manifest arm provenance")
        commit = HISTORICAL_COMMIT
        rc = archive / "receipts" / (folder.name + ".json")
        if rc.is_file():
            receipt = read(rc)
            if not receipt.get("ok") or receipt.get("tuning") != exp.get("tuning"):
                raise Gap("recording receipt treatment or exit differs", "identity_conflict")
            config["ledger_sha256"] = {k + ".ew4save": receipt[k + "_sha256"] for k in ("initial", "final")}
        config["provenance_receipt"] = str(rc if rc.is_file() else folder / "equivalence.json")
    else:
        raise Gap(
            "directory-only v2 comparison needs observatory-run.json with arm provenance, or --cohort-manifest"
        )
    plan = read(archive / "plan.json")
    tuning = exp["tuning"]
    mask = next(
        (
            k
            for k, v in plan["configs"].items()
            if (";".join(f"seat-{x}={exp['seat']}" for x in v) or "standard") == tuning
        ),
        tuning,
    )
    config.update(
        tuning=tuning,
        advisor_seed=int(exp.get("advisor_seed", exp["seed"])),
        advisor_seed_source="experiment.tsv" if "advisor_seed" in exp else "archived observe seed argument",
        budget="native-default",
    )
    arm = dict(
        id=mask,
        mask=mask,
        code_commit=commit,
        source_tree_sha256=tree_hash(commit),
        host_sha256=host,
        map_sha256=plan["map_sha256"],
        assets_sha256=plan["assets_manifest_sha256"],
        config_sha256=digest(canonical({"mask": mask, "switches": plan["configs"].get(mask, tuning)})),
    )
    if folder.parent.name == "trace-runs":
        trace = archive / "trace-build"
        arm["host_sha256"] = file_ref(trace / "observer.exe")["sha256"]
        arm["source_tree_sha256"] = digest(
            canonical(
                {"base_tree": tree_hash(commit), "observer.cpp": file_ref(trace / "observer.cpp")["sha256"]}
            )
        )
    return arm, config


def implicit(bases, candidates):
    sides = {}
    arms = {}
    for label, entries in (("baseline", bases), ("candidate", candidates)):
        idx = {}
        for entry in entries:
            arm, cfg = discover(entry)
            if label in arms and arm != arms[label]:
                raise Gap(f"{label} mixes source builds or treatment masks")
            arms[label] = arm
            exp = next(records(Path(cfg["path"]) / "experiment.tsv"))
            idx.setdefault((int(exp["seed"]), int(exp["seat"])), []).append(cfg)
        sides[label] = idx
    keys = sorted(sides["baseline"].keys() | sides["candidate"].keys())
    pairs = []
    for seed, seat in keys:
        pair = dict(pair_id=f"{seat}-{seed}", seat=seat, seed=seed)
        for k, idx in sides.items():
            rows = idx.get((seed, seat), [])
            pair[k] = rows[0] if rows else None
            if len(rows) > 1:
                pair["conflict"] = f"duplicate {k} entries for seed={seed} seat={seat}"
        pairs.append(pair)
    return dict(arms=arms, pairs=pairs)
