"""Run a bounded equivalence study, with the original data and weights kept read-only."""
from pathlib import Path
from dataclasses import asdict
import hashlib
import json
import struct
import sys

sys.path.insert(0, str(Path.cwd() / "tools"))
import calibrate_combat_model as c


def run(path, root, name):
    rows = c.load_harvest_tsv(path)
    seed_sets = c.split_seeds_zero_leakage(rows)
    features = root / "input.f32"
    if not features.exists():
        with features.open("xb") as f:
            for r in rows:
                f.write(struct.pack("<26f", *r["features"]))
            for v in (0., 1., -1., 1.e6, -1.e6, float("nan"), float("inf"), -float("inf")):
                f.write(struct.pack("<26f", *([v] * 26)))
    # Fixed stride over archived observations. No new simulation and no publication of rows.
    sample = rows[::41]
    splits = [c.filter_rows_by_seeds(sample, part) for part in seed_sets]
    metrics, models, norm = c.train_and_evaluate_split(*splits)
    folds = c.run_lro_cv(sample, lambda_grid=(1.0,))
    record = dict(n=len(rows), split=seed_sets, sample=list(map(len, splits)),
                  std=norm, metrics=metrics, folds=folds,
                  models={k: asdict(m) for k, m in models.items()})
    data = json.dumps(record, sort_keys=True, separators=(",", ":"), allow_nan=False).encode()
    with (root / (name + ".json")).open("xb") as f:
        f.write(data)
    c.emit_cpp_inl(root / (name + ".inl"), norm, models, {})
    print("all/sample/folds/heads", len(rows), record["sample"], folds["regions"], list(models))
    print("data", hashlib.sha256(path.read_bytes()).hexdigest(), "result", hashlib.sha256(data).hexdigest())


if __name__ == "__main__":
    run(Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3])
