"""Offline V3.4 gameplay and technical evaluation using this checkout.

No simulation is launched. Input folders and JSON files are read as evidence.
Use --require-pass when the command should also enforce the resulting verdict.
"""
import argparse
import json
import math
from pathlib import Path
import sys
import tempfile

TOOLS = Path(__file__).resolve().parent

EXPERIENCE = ("tactical", "tension", "war_pacing", "narrative", "cognitive")


def arguments(argv, evaluation):
    p = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    p.add_argument("--self-test", action="store_true", help="Run only the synthetic suites")
    p.add_argument("--require-pass", action="store_true")
    p.add_argument("--repo-tools", type=Path, default=TOOLS, help="Explicit tools directory for all evaluator imports")
    p.add_argument("--research-root", type=Path)
    p.add_argument("--output-dir", type=Path)
    p.add_argument("--seat", type=int)
    p.add_argument("--gates-json", type=Path)
    p.add_argument("--min-doctrine-retention", type=float)
    p.add_argument("--longgame-dir", type=Path)
    p.add_argument("--longgame-json", type=Path, help="Single or batch export for all five experience dimensions")
    for key in (*EXPERIENCE, "skill_trace", "agency", "alpha_rank", "metagame_9power", "blunder_recovery",
                "fog_audit", "symmetry_audit", "calibration"):
        p.add_argument("--" + key.replace("_", "-"), type=Path, dest=key + "_path")
    p.add_argument("--replayability-dir", "--replayability-json", "--replayability",
                   dest="replayability_source", type=Path)
    p.add_argument("--map-elites-dir", type=Path, dest="map_elites_source")
    ns = vars(p.parse_args(argv))
    ns.pop("repo_tools")
    if ns["seat"] is not None and ns["seat"] < 0:
        p.error("a seat must be nonnegative")
    if ns["self_test"]:
        if not __debug__:
            p.error("self-tests require Python assertions")
        return ns
    for name, value in ns.items():
        if not isinstance(value, Path) or name == "output_dir":
            continue
        if not value.exists() or name in {"research_root", "longgame_dir"} and not value.is_dir():
            p.error(f"invalid {name}")
        if not name.endswith(("_dir", "_source", "_root")) and not value.is_file():
            p.error(f"{name} must be a file")
    exported = ns.pop("longgame_json")
    for key in EXPERIENCE:
        k = key + "_path"
        ns[k] = ns[k] or exported
    config = ns.pop("gates_json")
    limits = {}
    if config:
        with config.open(encoding="utf-8-sig") as f:
            limits = json.load(f)
        if not isinstance(limits, dict) or not set(limits) <= evaluation.DEFAULT_V34_GATES.keys():
            p.error("malformed or unknown threshold")
        for name, v in limits.items():
            if evaluation._strict_float(v) is None:
                p.error(f"{name} must be finite and numeric")
    retention = ns.pop("min_doctrine_retention")
    if retention is not None:
        if not math.isfinite(retention) or retention < 0:
            p.error("retention must be finite and nonnegative")
        limits["d7_min_doctrine_retention_ratio"] = retention
    ns["gates_override"] = limits
    ns["output_dir"] = ns["output_dir"] or ns["research_root"] or Path.cwd()
    return ns


def main(argv=None):
    locate = argparse.ArgumentParser(add_help=False, allow_abbrev=False)
    locate.add_argument("--repo-tools", type=Path, default=TOOLS)
    selected = locate.parse_known_args(argv)[0].repo_tools.resolve()
    if not (selected / "world_endgame.py").is_file() or not (selected / "v34_eval" / "__init__.py").is_file():
        locate.error("incomplete evaluator directory")
    sys.path.insert(0, str(selected))
    import v34_eval as evaluation
    if Path(evaluation.__file__).resolve().parent.parent != selected:
        raise ValueError("conflicting evaluator already loaded")
    ns = arguments(argv, evaluation)
    we = evaluation._import_world_endgame(selected)
    if ns.pop("self_test"):
        with tempfile.TemporaryDirectory(prefix="v34_") as tmp:
            root = Path(tmp)
            negative = evaluation.run_selftest_part_a(we, root)
            paths = evaluation.run_selftest_part_b(we, root, negative)
            evaluation.run_selftest_part_c(we, root, negative, *paths)
        print("V3.4 synthetic suites A, B, C passed")
        return 0
    required = ns.pop("require_pass")
    summary = evaluation.evaluate_all(we, **ns)
    saved = evaluation.write_outputs(summary, ns["output_dir"])
    print(summary["overall_verdict"], json.dumps(summary["gate_counts"], sort_keys=True))
    for path in saved:
        print(path)
    return int(required and summary["overall_verdict"] != "ALL_GATES_PASS")


if __name__ == "__main__":
    raise SystemExit(main())
