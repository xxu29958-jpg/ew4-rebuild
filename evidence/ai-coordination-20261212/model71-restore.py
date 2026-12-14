"""Compare the archived Python fit with the embedded C++ model. No fitting or game process."""
import json
import math
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path.cwd() / "tools"))
import combat_calibration_models as c


def main():
    table, exported, result = map(Path, sys.argv[1:])
    data = json.loads(exported.read_text(encoding="utf8"))
    if data["schema_version"] != 1 or tuple(data["feature_names"]) != c.FEATURE_NAMES:
        raise ValueError("wrong input schema")
    rows = c.load_harvest_tsv(table)
    indices = list(range(c.FEATURE_COUNT))
    design = c.build_design_matrix(rows, data["feature_mean"], data["feature_std"], indices)
    live = list(struct.iter_unpack("<43f", result.read_bytes()))
    if len(live) != len(rows) + 8:
        raise ValueError("row count mismatch")
    clipped = sum(any(abs(x) > 12 for x in z) for z in design)
    print("rows", len(rows), "clipped", clipped)
    for n, (key, _, _) in enumerate(c.BINARY_HEADS + c.CONTINUOUS_HEADS):
        spec = data["heads"][key]
        common = dict(weights=spec["weights"], cholesky_lower_packed=spec["cholesky_lower_packed"],
                      train_n=spec["train_n"], feature_indices=indices, iterations=0)
        if n < 2:
            model = c.LaplaceLogisticModel(**common, l2_lambda=spec["l2_lambda"], temperature=spec["temperature"],
                grad_inf_norm=spec["grad_inf_norm"], val_log_loss_pre_temp=0., val_ece_pre_temp=0.,
                val_log_loss_post_temp=0.)
            preds = model.predict_proba(design)
        else:
            model = c.EmpiricalBayesRidgeModel(**common, alpha=spec["alpha"], beta=spec["beta"],
                noise_variance=spec["noise_variance"], gamma_effective=spec["gamma_effective"],
                log_evidence=spec["log_evidence"])
            preds, _ = model.predict(design)
        err = [abs(v - row[27 + 3 * n]) for v, row in zip(preds, live)]
        print(key, "max abs", max(err), "above 2e-6", sum(v > 2e-6 for v in err))
        if not all(map(math.isfinite, err)):
            raise ValueError("nonfinite outputs")


if __name__ == "__main__":
    main()
