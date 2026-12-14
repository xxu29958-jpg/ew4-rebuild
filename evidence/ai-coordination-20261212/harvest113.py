"""Account for legacy observations. No result is relabelled, fitted or written back."""
from collections import Counter
import csv
import hashlib
from pathlib import Path
import sys

sys.path.insert(0, str(Path.cwd() / "tools"))
import combat_calibration_models as combat


def run(path):
    raw = path.read_bytes()
    print(hashlib.sha256(raw).hexdigest(), combat.audit_harvest(raw))
    data = list(csv.DictReader(raw.decode().splitlines(), delimiter="\t"))
    split = combat.split_seeds_zero_leakage([{"seed": int(r["seed"])} for r in data])
    for name, seeds in zip(("train", "validation", "holdout"), split):
        rows = [r for r in data if int(r["seed"]) in seeds]
        cf = [r for r in rows if int(r["is_counterfactual"])]
        mismatched = []
        errors = Counter()
        for r in rows:
            flags = tuple(int(float(r[k])) for k in ("f21", "f22", "f23"))
            task = {(1, 0, 0): "advance", (0, 1, 0): "defend", (0, 0, 1): "withdraw"}[flags]
            if task == r["action_type"] or (task == "withdraw" and r["action_type"] == "restore_supply"):
                continue
            if int(r["is_counterfactual"]) != 1:
                raise ValueError("unexplained natural row")
            mismatched.append(r)
            errors[r["action_type"], task] += 1
        labels = ("siege_capture_binary", "front_hold_binary", "friendly_attrition_frac",
                  "enemy_attrition_frac", "withdrawal_survival_frac")
        n = [sum(float(r[label]) >= 0 for r in mismatched) for label in labels]
        print(name, seeds, len(rows), len(cf), len(mismatched), errors, n)


if __name__ == "__main__":
    run(Path(sys.argv[1]))
