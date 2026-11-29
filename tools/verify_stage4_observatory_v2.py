"""Stage 4 cross-ledger regression. All modified recordings are private scratch copies.

python -B tools/verify_stage4_observatory_v2.py --scratch OUT [--historical RUN --probed RUN --operators RUN]
"""

import argparse
from collections import Counter
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import shutil
from tempfile import TemporaryDirectory

import world_endgame
from endgame_core.observatory_v2 import DEFAULT_PLAN, compute
from endgame_core.observatory_v2_archives import discover
from endgame_core.observatory_v2_metrics import command_signature
from endgame_core.observatory_v2_render import markdown
from endgame_core.observatory_v2_selftest import PLAN, cell, fixture, run_v2_tests, write_rows
from endgame_core.observatory_v2_sources import Run, canonical, file_ref
from endgame_core.observatory_v2_witness import UNIT, from_entry, single, witness


def dump(path, value):
    path.write_bytes(canonical(value))


def cli(args):
    stream = io.StringIO()
    with redirect_stdout(stream):
        assert world_endgame.main(["--observatory-schema", "v2", *map(str, args)]) == 0
    return stream.getvalue()


def proj(raw, names):
    return {
        m: (c["value"], c["numerator"], c["denominator"], c["support"], c["reasons"])
        for m in names
        for c in [cell(raw, m, **({"scope": "global"} if m == "city_path" else {}))]
    }


def copy_source(src, dest):
    dest.mkdir()
    for n in (
        "experiment.tsv",
        "initial.ew4save",
        "final.ew4save",
        "steps.txt",
        "commands.tsv",
        "country-turns.tsv",
        "rounds.tsv",
        "cities.tsv",
        "theater-metrics.tsv",
        "timing.tsv",
        "unit-actions.tsv",
        "national-decisions.tsv",
    ):
        if (src / n).is_file():
            shutil.copyfile(src / n, dest / n)
    for sub in ("probe", "probes"):
        if (src / sub).is_dir():
            (dest / sub).mkdir()
            for p in (src / sub).glob("*.tsv"):
                shutil.copyfile(p, dest / sub / p.name)


class Routes:
    def __init__(self, root, source, base, candidate, arms, plan):
        self.root, self.source, self.base, self.candidate, self.arms, self.plan = (
            root,
            source,
            base,
            candidate,
            arms,
            plan,
        )
        self.names = [*UNIT, "city_path", "human_apt_median", "swing_volatility", "final_cities"]
        self.batch = root / "batch.json"
        dump(self.batch, dict(analysis=plan, experience_runs=[base]))
        self.freeze = {}
        for kind, args in (("single", ["--metrics", source]), ("batch", ["--batch-metrics", self.batch])):
            p = root / ("frozen-" + kind + ".json")
            p.write_text(cli(args), encoding="utf-8")
            self.freeze[kind] = dict(path=str(p), run_id=base["run_id"], source_dir=str(source))
        self.counts = Counter()

    def check(self, label, expected=None, all_metrics=False):
        # Use the same declared plan on all routes. Single CLI has a default plan; native
        # metric comparison below selects the common domains, and the batch tests extra cuts.
        native = single(Run(self.source, self.base), self.plan)
        names = self.names if not all_metrics else [*self.names, "assigned_reserves"]
        targets = proj(native, names)
        fresh = json.loads(cli(["--metrics", self.source]))
        batch = json.loads(cli(["--batch-metrics", self.batch]))["experience_runs"][0]
        routes = {"native": native, "fresh-single": fresh, "fresh-batch": batch}
        for k, entry in self.freeze.items():
            routes["frozen-" + k] = from_entry(entry, self.root, self.plan)
        for k, raw in routes.items():
            actual = proj(raw, names)
            assert actual == targets, (
                label,
                k,
                [(m, actual[m], targets[m]) for m in names if actual[m] != targets[m]][:1],
            )
            self.counts[k] += 1
        pair = dict(
            pair_id="planned",
            seed=native["identity"]["seed"],
            seat=native["identity"]["seat"],
            baseline=self.freeze["batch"],
            candidate=self.candidate,
        )
        manifest = dict(arms=self.arms, pairs=[pair], analysis=self.plan)
        typed = compute(manifest, self.root)
        assert typed["coverage"]["identity_pairs"] == 1, (label, typed["coverage"])
        for m in names:
            row = next(
                r
                for r in typed["rows"]
                if r["metric"] == m
                and r["method"] == "per_run_delta"
                and (m != "city_path" or r["slice"]["role"] == "global")
            )
            v, n, d, _, reasons = targets[m]
            assert (row["baseline"]["mean"] if row["baseline"] else None) == v, (label, m, row["baseline"], v)
            assert (row["support"]["baseline"]["opportunities"], row["support"]["baseline"]["successes"]) == (
                d,
                n,
            ), (label, m)
            if reasons:
                expected_reasons = {r["code"] for r in reasons}
                assert expected_reasons <= {
                    r["code"] for r in row["support"]["reasons"] if r["side"] == "baseline"
                }
        assert markdown(typed).startswith("# ") and row["support"]["expected"] == 1
        self.counts["cohort_manifest"] += 1
        for m, want in (expected or {}).items():
            assert targets[m][: len(want)] == want, (label, m, targets[m], want)
        return native


def cuts(data):
    lines = data.splitlines(keepends=True)
    if len(lines) < 2:
        return [b"", data.rstrip(b"\r\n")]
    first = lines[0]
    mid = len(lines) // 2
    return list(
        dict.fromkeys(
            [
                b"",
                first,
                first + lines[1][: max(1, len(lines[1]) // 2)],
                b"".join(lines[:2]),
                b"".join(lines[:mid]),
                b"".join(lines[:mid] + lines[mid + 1 :]),
                b"".join(lines[:-1]),
                data.rstrip(b"\r\n"),
                data.rstrip(b"\r\n") + b"\r",
            ]
        )
    )


def synthetic(root):
    base, ba = fixture(root / "baseline", mask="off-O")
    cand, ca = fixture(root / "candidate", mask="full")
    source = Path(base["path"])
    routes = Routes(root, source, base, cand, dict(baseline=ba, candidate=ca), PLAN)
    full = routes.check(
        "complete",
        dict(
            directive_execution_compliance_rate=(0.75, 3, 4),
            breach_effect_given_executed_fire=(0.5, 1, 2),
            tactical_retarget_on_new_contact=(0.2, 1, 5),
        ),
    )
    gold = proj(full, routes.names)
    q = source / "probe/opportunities.tsv"
    st = source / "probe/settlements.tsv"
    cc = source / "commands.tsv"
    rr = source / "rounds.tsv"

    def mutate(label, p, new, expected):
        original = p.read_bytes()
        try:
            p.write_bytes(new)
            return routes.check(label, expected)
        finally:
            p.write_bytes(original)

    lines = q.read_bytes().splitlines(keepends=True)
    mutate("remove-legal-gap", q, b"".join(lines[:4] + lines[5:]), {UNIT[0]: (None, None, None)})
    lines = st.read_bytes().splitlines(keepends=True)
    mutate(
        "only-positive-post", st, lines[0] + lines[2], {UNIT[0]: (0.75, 3, 4), UNIT[-1]: (None, None, None)}
    )
    mutate("missing-IV", st, lines[0], {UNIT[0]: (0.75, 3, 4), UNIT[-1]: (None, None, None)})
    rows = [dict(r) for r in Run(source, base).table("probe/settlements").rows]
    original = st.read_bytes()
    for r in rows:
        del r["_ref"]
    rows[0].update(hp_delta="-9", defender_hp_after="91", city_durability_after="91")
    write_rows(st, rows)
    routes.check("zero-to-effective", {UNIT[0]: (0.75, 3, 4), UNIT[-1]: (1.0, 2, 2)})
    st.write_bytes(original)
    mutate(
        "missing-last-nation",
        rr,
        b"".join(rr.read_bytes().splitlines(keepends=True)[:-1]),
        dict(swing_volatility=(None,), final_cities=(5,), city_path=(None,)),
    )
    mutate(
        "other-country-torn-tail",
        cc,
        cc.read_bytes()[:-4],
        dict(human_apt_median=gold["human_apt_median"][:3]),
    )
    for optional in ("honors", "diplomacy-events", "merit-ledger", "isolated-forces"):
        path = source / (optional + ".tsv")
        path.write_bytes(b"round\tseat\n")
        routes.check("optional-header-" + optional, dict(human_apt_median=gold["human_apt_median"][:3]))
    # Separate, verified full duplicate supplies raw rows to a truncated transfer.
    alt = root / "physical-witness"
    copy_source(source, alt)
    qraw = q.read_bytes()
    q.write_bytes(qraw[: len(qraw) // 2])
    for entry in routes.freeze.values():
        raw = from_entry({**entry, "witness_dir": str(alt)}, root, PLAN)
        assert cell(raw, UNIT[0])["value"] == 0.75 and cell(raw, UNIT[0])["support"]["witness_dir"] == str(
            alt.resolve()
        )
    q.write_bytes(qraw)
    try:
        from_entry({**routes.freeze["single"], "source_dir": cand["path"]}, root, PLAN)
    except ValueError:
        pass
    else:
        raise AssertionError("mislabeled frozen export accepted")
    sweep = {}
    for name in (
        "probe/opportunities",
        "probe/actions",
        "probe/settlements",
        "probe/reviews",
        "probe/front-intel",
        "probe/operators",
        "commands",
        "rounds",
        "cities",
        "theater-metrics",
        "country-turns",
        "timing",
    ):
        p = source / (name + ".tsv")
        original = p.read_bytes()
        variants = cuts(original)
        sweep[name] = len(variants)
        for i, prefix in enumerate(variants):
            p.write_bytes(prefix)
            observed = routes.check(f"{name}-{i}")
            for m, old in gold.items():
                c = cell(observed, m, **({"scope": "global"} if m == "city_path" else {}))
                if c["value"] is not None and old[0] is not None:
                    assert (c["value"], c["numerator"], c["denominator"]) == old[:3], (name, i, m, c, old)
        p.write_bytes(original)
    # Two simultaneous cuts and recovery of all files.
    qr, sr = q.read_bytes(), st.read_bytes()
    q.write_bytes(qr.splitlines(keepends=True)[0])
    st.write_bytes(sr.splitlines(keepends=True)[0])
    routes.check("multi-missing", {UNIT[0]: (None,), UNIT[-1]: (None,)})
    q.write_bytes(qr)
    st.write_bytes(sr)
    assert proj(routes.check("fully-restored"), routes.names) == gold
    return dict(
        routes=dict(routes.counts),
        cuts=sweep,
        invariants=[
            "removed legal gap cannot improve III",
            "success-only post-state cannot improve IV",
            "missing IV preserves III",
            "last nation required for global normalization",
            "other-country torn row / optional header preserves focal workload",
            "zero-damage shot changes IV alone",
        ],
        gold={m: list(v[:3]) for m, v in gold.items()},
    )


def real(root, path, probed):
    arm, existing = discover(path)
    source = root / "transfer"
    copy_source(path, source)
    cfg = {**existing, "path": str(source), "run_id": path.name + "-copy"}
    run = Run(source, cfg)
    cfg["command_domains"] = {
        str(run.seat): command_signature(
            [r for r in run.table("commands").rows if r["seat"] == str(run.seat)]
        )
    }
    dump(source / "observatory-run.json", dict(arm=arm, run=cfg))
    # The real opposite arm is supplied by the caller's archive, not a relabeled copy.
    opposite = (
        path.parents[2] / "fra-1823-off-O" / "on" if probed else path.parent / "domination-fra-1841-off-O"
    )
    if probed:
        opposite = path.parent.parent / "fra-1823-off-O" / "on"
    ca, cand = discover(opposite)
    routes = Routes(root, source, cfg, cand, dict(baseline=arm, candidate=ca), DEFAULT_PLAN)
    full = routes.check("real-full", all_metrics=True)
    expected = proj(full, routes.names)
    tests = ["rounds.tsv", "commands.tsv"] + (
        ["probe/opportunities.tsv", "probe/settlements.tsv"] if probed else []
    )
    for name in tests:
        p = source / name
        raw = p.read_bytes()
        if name == "commands.tsv":
            p.write_bytes(raw[:-3])
            routes.check(name, dict(human_apt_median=expected["human_apt_median"][:3]))
        elif name == "rounds.tsv":
            p.write_bytes(b"".join(raw.splitlines(keepends=True)[:-1]))
            routes.check(name, dict(swing_volatility=(None,), final_cities=expected["final_cities"][:3]))
        else:
            p.write_bytes(raw.splitlines(keepends=True)[0])
            wants = {UNIT[-1]: (None,)}
            if name.endswith("settlements.tsv"):
                wants[UNIT[0]] = expected[UNIT[0]][:3]
            routes.check(name, wants)
        p.write_bytes(raw)
    assert proj(routes.check("real-restored"), routes.names) == expected
    return dict(
        run=str(path), routes=dict(routes.counts), known_focal_workload=expected["human_apt_median"][:3]
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scratch", type=Path, required=True)
    parser.add_argument("--historical", type=Path)
    parser.add_argument("--probed", type=Path)
    parser.add_argument("--operators", type=Path)
    args = parser.parse_args()
    args.scratch = args.scratch.resolve()
    args.scratch.mkdir(parents=True, exist_ok=True)
    run_v2_tests()
    result = {}
    for kind, path in (("synthetic", None), ("historical", args.historical), ("probed", args.probed)):
        if kind != "synthetic" and path is None:
            continue
        with TemporaryDirectory(dir=args.scratch, prefix=kind + "-") as tmp:
            result[kind] = (
                synthetic(Path(tmp))
                if kind == "synthetic"
                else real(Path(tmp), path.resolve(), kind == "probed")
            )
    if args.operators:
        path = args.operators.resolve()
        ledger = path / "probes/operators.tsv"
        run = Run(path, dict(ledger_sha256={"probes/operators.tsv": file_ref(ledger)["sha256"]}))
        result["operators"] = {
            m: witness(m, {}, run, {}) for m in ("u_arrived_per_chosen", "u_arrived_per_opportunity")
        }
        assert result["operators"]["u_arrived_per_opportunity"]["denominator"] > 0
    dump(args.scratch / "cross-ledger.json", result)
    print(json.dumps({k: v.get("routes", v) for k, v in result.items()}, ensure_ascii=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
