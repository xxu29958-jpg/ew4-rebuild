"""No gameplay or fitting. Check both observation paths before labels can enter a split."""
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from combat_calibration_models import HARVEST_FIELDS, LEGACY_FIELDS, parse_harvest, audit_harvest
from calibrate_combat_model import generate_synthetic_harvest_tsv
from strategy_lab.observations import observations


def table(*rows, fields=HARVEST_FIELDS):
    return ("\t".join(fields) + "\n" +
            "".join("\t".join(str(row[k]) for k in fields) + "\n" for row in rows)).encode()


class MeasurementTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "independent.tsv"
            generate_synthetic_harvest_tsv(path, 1, 3)
            lines = path.read_text().splitlines()
            if tuple(lines[0].split("\t")) != HARVEST_FIELDS:
                raise ValueError("header differs")
            cls.row = dict(zip(HARVEST_FIELDS, lines[1].split("\t"), strict=True))

    def test_identity(self):
        data = b"group\ttrip\tamount\n9007199254740993\t1\t0.5\n9007199254740992\t1\t0.25\n"

        def read(buf):
            return list(observations(buf, ("group", "trip", "amount"), integers=("group", "trip"),
                                     measurements=("amount",), key=("group", "trip")))

        groups = read(data)
        self.assertEqual(groups[0]["group"] - groups[1]["group"], 1)
        for bad in (data.replace(b".25", b"inf"), data + b"9007199254740992.0\t1\t0.5\n",
                    data.replace(b"trip", b"group"), data.replace(b"group\ttrip", b"trip\tgroup"),
                    data + b"1\t1.9\t1\n", data + b"1\t2\tNaN\n", data + b"1\t2\n", data + b"1\t2\t3\t4\n"):
            self.assertRaises(ValueError, read, bad)

    def test_primary(self):
        primary = dict(self.row, is_counterfactual=1, subfront_idx=1, primary_subfront=1)
        other = dict(primary, subfront_idx=0)
        self.assertEqual(parse_harvest(table(primary))[0]["subfront_idx"], 1)
        self.assertRaisesRegex(ValueError, "wrong intervention", parse_harvest, table(other))
        self.assertRaisesRegex(ValueError, "invalid primary", parse_harvest,
                               table(primary, dict(other, primary_subfront=0)))
        split = dict(other, is_counterfactual=0)
        self.assertEqual(len(parse_harvest(table(split, primary))), 2)
        self.assertRaisesRegex(ValueError, "mission mismatch", parse_harvest, table(dict(split, action_type="defend")))
        self.assertRaisesRegex(ValueError, "mission mismatch", parse_harvest, table(dict(primary, f22=1)))
        legacy = table(self.row, dict(primary, action_type="withdraw"), fields=LEGACY_FIELDS)
        self.assertEqual(audit_harvest(legacy), {"natural": 1, "intervention": 1, "unknown endpoint": 2,
                                               "intervention/mission mismatch": 1,
                                               "intervention/uncertified legacy intervention": 1})
        self.assertRaisesRegex(ValueError, "uncertified", parse_harvest, table(primary, fields=LEGACY_FIELDS))
        self.assertEqual(len(parse_harvest(table(self.row, fields=LEGACY_FIELDS))), 1)

    def test_labels(self):
        early = dict(self.row, terminal=1, observed_until=3)
        self.assertEqual(parse_harvest(table(early))[0]["terminal"], 1)
        self.assertEqual(audit_harvest(table(early))["early terminal"], 1)
        for bad in (dict(observed_until=3), dict(observed_until=6, terminal=1), dict(terminal=2),
                    dict(round=1.1), dict(seed=-1), dict(seed=2**32), dict(is_counterfactual=0.25),
                    dict(front_hold_binary=1.9), dict(siege_capture_binary=-0.2), dict(f01="nan"),
                    dict(f21="1.00000000000000001"), dict(friendly_attrition_frac=1.01),
                    dict(lanch_own_loss=1.01), dict(action_type="unrecognized")):
            self.assertRaises(ValueError, parse_harvest, table(dict(self.row, **bad)))
        self.assertRaises(ValueError, parse_harvest, table(self.row, self.row))


if __name__ == "__main__":
    unittest.main()
