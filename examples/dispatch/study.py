"""Optimize only delivery preferences, lock the selection, then score fresh cases."""
from __future__ import annotations

import argparse
from collections import Counter, defaultdict
from dataclasses import asdict
import json
from pathlib import Path
from statistics import fmean
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from adapter import DEFAULT, FIXED, HERE, ROOT, Request, decode, identity, normalized_sha, require, run
from strategy_lab import alpha_rank, artifacts, diversity, league, optimization, statistics, validation

TUNE_NETWORKS = ("canal", "ridge", "hub")
TEST_NETWORKS = TUNE_NETWORKS + ("delta",)
SERIES = "relay.1/policy"
ANCHORS = ((31, 35, 45, 65), (0, 0, 0, 100), (100, 100, 100, 0))
FITNESS = "profit-margin/100; lower-quarter loss 0.35; delivery shortfall squared"
LEAGUE = ("fixed", "trained", "archive", "cma")


def plan(part, networks, count):
    out = []
    for name in networks:
        for i in range(count):
            first, seed = artifacts.seeded_case(f"{SERIES}/{part}/{name}", i, 2)
            out.append((name, seed, first))
    return out


def split():
    tune = plan("selection", TUNE_NETWORKS, 4)
    test = plan("final", TEST_NETWORKS, 8)
    seeds = [x[1] for x in tune + test]
    require(len(set(seeds)) == len(seeds), "overlapping study groups")
    with (HERE / "events.tsv").open(encoding="utf8") as f:
        next(f)
        trained = {int(line.split("\t")[2]) for line in f}
    require(not trained.intersection(seeds), "overlap with calibration studies")
    return tune, test


def sha():
    files = [HERE / "adapter.py", HERE / "ledger.py", HERE / "study.py",
             *(ROOT / "tools/strategy_lab").glob("*.py")]
    return artifacts.fingerprint({file.name: normalized_sha(file) for file in files})


def publish(path, data, verify):
    if path.exists():
        stored = json.loads(path.read_text(encoding="utf8"))
        require(artifacts.fingerprint(stored) == artifacts.fingerprint(data), f"changed result {path.name}")
    else:
        require(not verify, f"missing result {path.name}")
        artifacts.atomic_json(path, data)


class Study:
    def __init__(self, exe, root, model, verify):
        self.exe = exe.resolve()
        self.build = identity(exe, model)
        self.folder = root
        self.verify = verify
        self.executed = self.reused = 0
        self.tune, self.test = split()
        self.memo = {}
        self.design = dict(build=self.build, experiment=sha(), tuning=self.tune, test=self.test, objective=FITNESS)
        if not verify:
            root.mkdir(parents=True, exist_ok=True)
        publish(root / "plan.json", self.design, verify)

    def evaluate(self, tag, requests):
        # Keep expensive work separate from analysis. Only semantically complete,
        # byte-identical runs can be reused under this experiment identity.
        folder = self.folder / "runs" / tag
        request = dict(build=self.build, requests=[asdict(r) for r in requests])
        result = []

        def produce(where):
            require(not self.verify, "missing frozen match")
            where.mkdir(parents=True, exist_ok=False)
            with (where / "results.tsv").open("xb") as f:
                f.write(run(self.exe, requests))

        def validate(where):
            rows = decode((where / "results.tsv").read_bytes(), requests, self.build)
            result.extend(rows)

        if artifacts.verified_run(folder, request, ("results.tsv",), produce, validate):
            self.executed += len(requests)
        else:
            self.reused += len(requests)
        return result

    def tune_policy(self, policy):
        if policy in self.memo:
            return self.memo[policy]
        requests = []
        for net, seed, first in self.tune:
            requests.extend([Request(net, seed, first, policy, FIXED), Request(net, seed, first, FIXED, policy)])
        rows = self.evaluate("train-" + "-".join(map(str, policy)), requests)
        samples = []
        for i, r in enumerate(rows):
            own, other = ("left", "right") if i % 2 == 0 else ("right", "left")
            fields = ("map_key", "seed", "first", "initial", "traffic", "demand")
            key = tuple(r[k] for k in fields)
            samples.append((key, (r[own + "_profit"] - r[other + "_profit"]) / 100,
                            r[own + "_sent"], r[own + "_served"]))
        self.memo[policy] = samples
        return samples

    def objective(self, genome):
        policy = decode_genes(genome)
        baseline = self.tune_policy(DEFAULT)
        proposed = self.tune_policy(policy)
        require([r[0] for r in proposed] == [r[0] for r in baseline], "unpaired training demand")
        result = diversity.compute_cvar_fitness([r[1] for r in proposed], [r[1] for r in baseline])
        sent, served = (sum(r[i] for r in proposed) for i in (2, 3))
        require(sent > 0, "policy never offers a trip")
        service = served / sent
        volume = sent / (len(proposed) * 24)
        loss = optimization.interval_loss([("service", "delivered", service, (.75, 1.))], {"service": 1.})
        return dict(policy=policy, descriptors=[volume, service], service_penalty=loss["total_loss"],
                    objective=result["fitness"] - loss["total_loss"], **result)


def decode_genes(x):
    return (round(x[0] * .8), round(x[1] * .4), round(x[2] * .2), round(x[3]), 1, 1)


def select(study):
    # Recreate the optimizer in scratch even during offline verification.
    # The recorded match cache makes this independent of simulator execution.
    require(decode_genes(ANCHORS[0]) == DEFAULT, "baseline drift")
    space = diversity.Space(4, 0, 100, ANCHORS)
    settings = dict(n_init=9, batch_size=8, sigma_iso=16., sigma_line=.28, seed=3101,
                    experiment=artifacts.fingerprint(study.design))
    archive = diversity.MapElitesArchive(mode="grid2d", grid_bins=12)
    evaluated = defaultdict(list)

    def score(g, eid):
        result = study.objective(g)
        evaluated["archive"].append(dict(eid=eid, genes=g, **result))
        return result["descriptors"], result["objective"], {"eid": eid}

    with tempfile.TemporaryDirectory(prefix="relay_qd_") as tmp:
        checkpoint = Path(tmp) / "generation.json"
        diversity.run_map_elites(score, archive, space, n_generations=1, checkpoint_path=checkpoint, **settings)
        # Crossing a serialization boundary must restore the Gaussian generator
        # and insertion order, including after a JSON reader reordered keys.
        checkpoint.write_text(json.dumps(json.loads(checkpoint.read_text()), sort_keys=True), encoding="utf8")
        resumed = diversity.MapElitesArchive.load(checkpoint)
        diversity.run_map_elites(score, resumed, space, n_generations=1, **settings)
    require(resumed.total_evaluations == 25, "missing archive evaluations")
    selected = [FIXED, DEFAULT]
    ranked = sorted(resumed.cells.values(), key=lambda e: (-e["fitness"], e["genome"]))
    choices = [decode_genes(e["genome"]) for e in ranked if decode_genes(e["genome"]) not in selected]
    require(choices, "no distinct archived policy")
    selected.append(choices[0])

    def loss(z):
        g = [round(x) for x in z]
        result = study.objective(g)
        evaluated["cma"].append(dict(eid=len(evaluated["cma"]), genes=g, **result))
        return -result["objective"]

    opt = optimization.SimpleCMAES(ANCHORS[0], 22., [(0, 100)] * 4, popsize=8, seed=3102)
    opt.optimize(loss, generations=3)
    ranked = sorted(evaluated["cma"], key=lambda x: (-x["objective"], x["policy"]))
    choices = [r["policy"] for r in ranked if r["policy"] not in selected]
    require(choices, "no distinct optimized policy")
    selected.append(choices[0])
    require(len(evaluated["cma"]) == 25 and len(evaluated["archive"]) == 25, "selection effort")
    record = dict(plan=artifacts.fingerprint(study.design), evaluations=dict(evaluated),
                  unique=len(study.memo), archive=resumed.to_dict(), selected=dict(zip(LEAGUE, selected)))
    # No holdout call above this point. Re-evaluation of an existing run
    # must reproduce these choices exactly before reading final outcomes.
    publish(study.folder / "selection.json", record, study.verify)
    return selected, artifacts.fingerprint(record)


def contrast(rows, new, old):
    # Assign the alternative to one seat while holding the other policy
    # fixed. A seed is the independent unit for all roles and opponents.
    table = {(r["seed"], r["i"], r["j"]): r for r in rows}
    records = defaultdict(list)
    by_domain, by_seed = defaultdict(list), defaultdict(list)
    for seed in sorted({r["seed"] for r in rows}):
        for opponent in range(len(LEAGUE)):
            for side, peer in (("left", "right"), ("right", "left")):
                def row(index):
                    key = (index, opponent) if side == "left" else (opponent, index)
                    return table[(seed, *key)]

                before, after = row(old), row(new)
                for col in ("map_key", "initial", "traffic", "demand", "first", peer, "model", "source"):
                    require(before[col] == after[col], "trial inputs differ")
                a, b = side + "_profit", peer + "_profit"
                pairs = {k: (before[side+"_"+k], after[side+"_"+k])
                         for k in ("profit", "cost", "sent", "served", "late", "beaten")}
                pairs["margin"] = (before[a] - before[b], after[a] - after[b])
                pairs["peer_profit"] = before[b], after[b]
                for metric, (x, y) in pairs.items():
                    records[metric].append((seed, (opponent, side), x, y))
                delta = pairs["margin"][1] - pairs["margin"][0]
                by_domain[before["network"]].append(delta)
                by_seed[seed].append(delta)
    clustered = [fmean(x) for x in by_seed.values()]
    wins, losses = sum(x > 0 for x in clustered), sum(x < 0 for x in clustered)
    return dict(metrics={k: statistics.paired_differences(v, 3104) for k, v in records.items()},
                mean_margin_by_network={k: fmean(v) for k, v in by_domain.items()},
                seed_signs=dict(better=wins, worse=losses, same=len(clustered)-wins-losses),
                sign_p_two_sided=statistics.exact_sign_test_p(wins, losses)[0],
                signed_rank_p_two_sided=statistics.wilcoxon_signed_rank_p(clustered)[0])


def assess(study, selected, selection_id):
    n = len(selected)
    requests = [Request(net, seed, first, a, b) for net, seed, first in study.test
                for a in selected for b in selected]
    rows = study.evaluate("held-out", requests)
    seeds = [s for _, s, _ in study.test]
    samples, starts = [], {}
    for idx, d in enumerate(rows):
        i, j = (idx//n) % n, idx % n
        d.update(i=i, j=j)
        key = tuple(d[k] for k in ("network", "first", "initial", "traffic", "demand"))
        require(starts.setdefault(d["seed"], key) == key, "unmatched final matrix")
        samples.append((d["seed"], i, j, (d["left_profit"] - d["right_profit"]) / 100))
    raw = league.grid(seeds, range(n), samples)
    matrices = [league.paired_roles(matrix) for matrix in raw]
    ranking = league.report(matrices, alpha=1., population=50, resamples=300, seed=3103)
    directed = alpha_rank._avg_nested(raw)
    role_rank = alpha_rank.alpha_rank_multipop([directed, [[-x for x in row] for row in directed]], 1.)
    sweep = alpha_rank.alpha_sweep(ranking["mean_payoff"], alphas=[.1, .5, 1., 2.])
    comparisons = {f"{LEAGUE[new]}_minus_{LEAGUE[old]}": contrast(rows, new, old)
                   for new, old in ((1, 0), (2, 1), (3, 1))}
    checks = []

    def gate(name, value, expectation, predicate):
        status = validation.parse_metric_num({"x": value}, ["x"], lo=0)
        checks.append(validation.num_gate(name, "study", name, *status, expectation, predicate))

    gate("complete matches", len(rows), str(len(study.test) * n**2), lambda x: x == len(study.test)*n**2)
    gate("single decision budget", max(d["high"] for d in rows), "<=96", lambda x: x <= 96)
    gate("stationary residual", ranking["alpha_rank"]["l1_residual"], "<=1e-8", lambda x: x <= 1e-8)
    gate("role residual", role_rank["l1_residual"], "<=1e-8", lambda x: x <= 1e-8)
    require(validation.rollup_status(checks) == "PASS", "unresolved study evidence")
    costs = Counter()
    for r in rows:
        for k in ("steps", "nodes", "single", "tree", "staged", "depth4", "extra", "selected", "receipts"):
            costs[k] += r[k]
        for k in ("cost", "served", "late", "beaten", "revenue"):
            costs[k] += r["left_" + k] + r["right_" + k]
    result = dict(selection_sha256=selection_id, groups=len(seeds), matches=len(rows),
                  policies=dict(zip(LEAGUE, selected)), totals=dict(costs), checks=checks, comparisons=comparisons,
                  league=ranking, alpha_sensitivity=sweep, directed=directed, role_rank=role_rank,
                  raw_sha256=artifacts.file_sha256(study.folder / "runs/held-out/results.tsv"))
    publish(study.folder / "results.json", result, study.verify)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--model", type=Path, default=HERE / "dispatch_model.hpp")
    parser.add_argument("--verify", action="store_true", help="Only read registered runs, no simulation")
    parser.add_argument("--select-only", action="store_true", help="Freeze policies before holding the tournament")
    args = parser.parse_args()
    study = Study(args.exe, args.folder, args.model, args.verify)
    selected, lock = select(study)
    print("locked", lock, dict(zip(LEAGUE, selected)), "unique", len(study.memo), flush=True)
    if not args.select_only:
        result = assess(study, selected, lock)
        print("held", result["groups"], "matches", result["matches"], result["totals"])
        for name, pair in result["comparisons"].items():
            effect = pair["metrics"]["margin"]
            print(name, "margin", effect["paired_delta"]["mean"], effect["ci95"])
    print("new matches", study.executed, "verified reuse", study.reused)


if __name__ == "__main__":
    main()
