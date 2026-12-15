"""The stricter CLI path keeps the final campaigns out of every fitted model."""
import contextlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import calibrate_combat_model as app  # noqa: E402


class Campaigns(unittest.TestCase):
    def test_crossed(self):
        with tempfile.TemporaryDirectory() as folder:
            work = Path(folder)
            tsv = work / "input.tsv"
            app.generate_synthetic_harvest_tsv(tsv, n_seeds=10, rows_per_seed=20)
            rows = app.harvest.parse_harvest(tsv.read_bytes())
            _, _, held = app.split_seeds_zero_leakage(rows)
            fits = []
            fitter = app.calibration.fit

            def trace(task, training, tuning, *args, **kwargs):
                seen = {x[task.group] for part in (training, tuning) for x in part}
                self.assertFalse(seen & set(held))
                fits.append({r["region_group"] for part in (training, tuning) for r in part})
                return fitter(task, training, tuning, *args, **kwargs)

            with patch.object(app.calibration, "fit", trace), contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(app.main(["--input", str(tsv), "--output-dir", str(work),
                                           "--crossed-regions", "--lambda-grid", "1.0",
                                           "--min-rows-per-head", "5"]), 0)
            report = json.loads((work / "calibration_report.json").read_bytes())
            self.assertIsNone(report["lro_cv"])
            regions = set(app.DEFAULT_REGIONS)
            self.assertEqual(fits, [regions] + [regions - {r} for r in app.DEFAULT_REGIONS])
            folds = report["crossed_regions"]
            self.assertEqual(set(folds), regions)
            self.assertEqual(sum(f["test"]["rows"] for f in folds.values()), report["provenance"]["test_rows"])
            self.assertTrue(all(f["scores"] for f in folds.values()))


if __name__ == "__main__":
    unittest.main()
