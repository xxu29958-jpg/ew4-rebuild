"""Test shared gates, the CLI contract and absence of evidence without a game process."""
import hashlib
import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

TOOLS = Path(__file__).resolve().parents[1] / "tools"
sys.path.insert(0, str(TOOLS))
from strategy_lab import artifacts, validation as v
from v34_eval import common


class Validation(unittest.TestCase):
    def test_metrics(self):
        self.assertIs(common._parse_metric_num, v.parse_metric_num)
        self.assertIs(common._rollup_status, v.rollup_status)
        self.assertIs(common._num_gate, v.num_gate)

        def measure(x):
            parsed = v.parse_metric_num(dict(rate=x), ["rate"], lo=0, hi=1)
            return v.num_gate("q", "service", "rate", *parsed, ">= 0.35", lambda y: y >= .35)

        above, below = measure(.350001), measure(.349999)
        self.assertEqual(above["observed"], below["observed"])
        self.assertEqual(above["status"], "PASS")
        self.assertEqual(below["status"], "FAIL")
        self.assertEqual(v.rollup_status([measure(None)]), "PENDING")
        self.assertEqual(v.rollup_status([above, measure(None)]), "PARTIAL_PASS")
        self.assertEqual(v.rollup_status([below, above, measure(None)]), "FAIL")
        self.assertEqual(v.rollup_status([]), "PENDING")
        for x in [True, "0.35", math.inf, math.nan, 10**5000, -10., 1.0001]:
            self.assertEqual(measure(x)["status"], "FAIL")
        with self.assertRaises(ValueError):
            v.rollup_status([{"status": "unchecked"}])

    def test_schedule(self):
        series = "Market/Week/2"
        for i in range(500):
            first, seed = artifacts.seeded_case(series, i, 5, offset=2)
            self.assertEqual(first, (i + 2) % 5)
            self.assertEqual(seed, int(hashlib.sha256(f"{series}/{i}".encode()).hexdigest()[:8], 16))
        for args in [("", 4, 5), ("s", -1, 2), ("s", True, 2), ("s", 0, 0)]:
            with self.assertRaises(ValueError):
                artifacts.seeded_case(*args)

    def test_cli(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            doc = root / "data.json"
            report = root / "output"

            def run(*args, code=0):
                proc = subprocess.run([sys.executable, "-I", "-B", "-S", TOOLS / "v34_gameplay_eval.py",
                                       "--output-dir", report, *args], capture_output=True, cwd=root)
                self.assertEqual(proc.returncode, code, proc.stderr[-300:])
                if code != 2:
                    return json.loads((report / "v34_9dim_gameplay_summary.json").read_text(encoding="utf8"))

            self.assertEqual(run("--require-pass", code=1)["gate_counts"],
                             dict(total=48, pending=48, fail=0, **{"pass": 0}))
            doc.write_text('{"rate": 1}', encoding="utf8")
            run("--gates-json", doc, code=2)
            doc.write_text('{"d2_min_tactical_entropy": true}', encoding="utf8")
            run("--gates-json", doc, code=2)
            doc.write_text("{", encoding="utf8")
            run("--longgame-json", root / "absent.json", code=2)
            shorthand = run("--longgame-json", doc)
            flags = ("--tactical", "--tension", "--war-pacing", "--narrative", "--cognitive")
            explicit = run(*(v for flag in flags for v in (flag, doc)))
            self.assertEqual(shorthand["all_gates"], explicit["all_gates"])
            self.assertGreater(shorthand["gate_counts"]["fail"], 0)


if __name__ == "__main__":
    unittest.main()
