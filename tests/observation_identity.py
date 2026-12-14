"""Verify portable run reuse and 1805 campaign identity without launching an observer."""
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import observation_runs as obs
from strategy_lab.artifacts import atomic_json, file_sha256, verified_run


def require(value):
    if not value:
        raise AssertionError("run identity check")


def reject(fn):
    try:
        fn()
    except ValueError:
        return
    raise RuntimeError("unexpected cache hit or validation success")


def check_reuse(root):
    out = root / "job"
    request = dict(seed=4, build="test", horizon=8, configuration=[0.3, 1.2])
    called = []

    def produce(folder):
        called.append(folder)
        folder.mkdir()
        (folder / "events").write_text("tick:order")
        (folder / "end").write_text("8")

    def check(folder):
        require((folder / "end").read_text() == "8")

    def use(q):
        return verified_run(out, q, ["events", "end"], produce, check)

    require(use(request))
    require(not use(dict(reversed(list(request.items())))))
    for k, v in (("seed", 77), ("build", "other"), ("horizon", 9), ("configuration", [0.3, 1.1])):
        reject(lambda: use(request | {k: v}))
    (out / "events").write_text("other")
    reject(lambda: use(request))
    (out / "events").write_text("tick:order")
    receipt = out / "run-complete.json"
    data = json.loads(receipt.read_text())
    data["request"]["seed"] = 9
    atomic_json(receipt, data)
    reject(lambda: use(request))
    require(called == [out])
    incomplete = root / "truncated"

    def partial(folder):
        folder.mkdir()
        (folder / "events").write_text("only one")

    reject(lambda: verified_run(incomplete, request, ["events", "end"], partial, lambda _: None))
    reject(lambda: verified_run(incomplete, request, ["events", "end"], produce, check))
    require(not (incomplete / "run-complete.json").exists() and called == [out])


def check_domain(root):
    assets = root / "assets"
    (assets / "theater").mkdir(parents=True)
    exe = root / "observer"
    scenario = "world1805-theater.btl"
    exe.write_text("test")
    for name in (scenario, "combat-catalog.txt", "content-id.txt", "theater/world1805.bin",
                 "theater/command-centers.txt", "theater/command-roster.txt", "theater/1805-1.btl"):
        (assets / name).write_text(name)

    def identity(seeds, seat=1):
        return obs.training_id(exe, assets, scenario, seat, 20, seeds)

    baseline = SimpleNamespace(experiment=identity([18, 19]))
    obs.check_validation(baseline, identity([20, 21]))
    reject(lambda: obs.check_validation(baseline, identity([19, 20])))
    reject(lambda: obs.check_validation(baseline, identity([20, 20])))
    reject(lambda: obs.check_validation(baseline, identity([20, 21], seat=0)))
    reject(lambda: obs.check_validation(SimpleNamespace(experiment=None), identity([20])))
    exe.write_text("updated")
    reject(lambda: obs.check_validation(baseline, identity([20, 21])))
    exe.write_text("test")
    (assets / "theater/1805-1.btl").write_text("another opening")
    reject(lambda: obs.check_validation(baseline, identity([20, 21])))
    # An old or partial directory may be read separately but cannot satisfy a new execution request.
    stale = root / "legacy"
    stale.mkdir()
    (stale / "rounds.tsv").write_text("round\tseat\n1\t1\n")
    before = file_sha256(stale / "rounds.tsv")
    with patch.object(obs.subprocess, "run", side_effect=AssertionError("unexpected launch")):
        reject(lambda: obs.observe(exe, assets, scenario, 1, 19, 20, stale))
    require(before == file_sha256(stale / "rounds.tsv"))


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        check_reuse(Path(temp))
        check_domain(Path(temp))
    print("verified reuse, changed input/output, interrupted runs and disjoint validation OK")
