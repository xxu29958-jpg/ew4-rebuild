"""Reconstruct the archived 5 x 5 matrix. No observer or game process is used."""
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import metagame_alpha_rank as metagame
from strategy_lab import alpha_rank as ar, league


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def rejected(fn):
    try:
        fn()
    except ValueError:
        return
    raise ValueError("bad matrix accepted")


def verify():
    path = ROOT / "evidence/ai-coordination-20261212/league90.json"
    archive = json.loads(path.read_text(encoding="utf8"))
    seeds, strategies, rows = (archive[k] for k in ("seeds", "strategies", "records"))
    raw = league.grid(seeds, strategies, reversed(rows))
    for malformed in (rows[:-1], rows + rows[:1], rows[:-1] + [[*rows[-1][:3], float("nan")]]):
        rejected(lambda: league.grid(seeds, strategies, malformed))
    rejected(lambda: league.grid(seeds + seeds[:1], strategies, rows))
    rejected(lambda: league.grid(seeds, strategies + strategies[:1], rows))
    matrices = [league.paired_roles(m) for m in raw]
    current = league.report(matrices, alpha=10, population=50, resamples=300, seed=1805)
    require(current["mean_payoff"] == archive["mean"], "archived mean")
    require(max(abs(x - y) for x, y in zip(current["alpha_rank"]["pi"], archive["pi"], strict=True)) < 1e-11,
            "archived stationary distribution")
    require(abs(current["hodge"]["nti"] - archive["nti"]) < 1e-12, "archived nontransitivity")
    require(current["bootstrap"] == ar.bootstrap_alpha_rank(matrices, alpha=10, m=50, n_boot=300), "bootstrap")

    # Feed the same measured margins through the existing harvest entry.
    # That caller keeps the directed matrix. Role averaging is opt-in.
    with tempfile.TemporaryDirectory() as directory:
        args = SimpleNamespace(doctrines=",".join(strategies), seeds=",".join(map(str, seeds)),
                               seat_a=0, seat_b=1, country_a="first", country_b="second", output_dir=directory,
                               workers=2, use_tuning=True, exe="unused", assets="unused", scenario="archive",
                               rounds=20, alpha=10, m=50, n_boot=30)
        lookup = {f"seed_{s}_d{i}_vs_d{j}": value for s, mat in zip(seeds, raw)
                  for i, row in enumerate(mat) for j, value in enumerate(row)}

        def completed(*params):
            return params[-2]

        def recorded(folder):
            return {"first": {"score": lookup[folder.name]}, "second": {"score": 0.}}

        with patch.object(metagame, "_run_observe_once", completed), \
                patch.object(metagame, "_parse_rounds_final_metrics", recorded):
            require(metagame.cmd_harvest_doctrine_matrix(args) == 0, "caller")
        payload = json.loads((Path(directory) / "doctrine_alpha_rank_report.json").read_text(encoding="utf8"))
        require(payload["per_seed_payoffs"] == raw and payload["mean_payoff"] == ar._avg_nested(raw), "directed")
        require(payload["alpha_rank"] == ar.alpha_rank_singlepop(ar._avg_nested(raw), 10, 50), "rank")
    print(f"{len(rows)} archived observations, both roles and directed matrix verified")


if __name__ == "__main__":
    verify()
