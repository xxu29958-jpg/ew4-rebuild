import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from classic_scenarios import ORIGINAL_UNLISTED_SCENARIOS, classic_scenario_paths


class ClassicScenarioPathsTest(unittest.TestCase):
    def test_original_branches_and_tutorials_only(self):
        with tempfile.TemporaryDirectory() as directory:
            assets = Path(directory)
            expected = sorted((*ORIGINAL_UNLISTED_SCENARIOS, 'first.btl', 'alternate.btl'))
            for name in [*expected, 'custom.btl']:
                (assets / name).touch()
            entries = {'first.btl': {'file': 'first.btl', 'file2': 'alternate.btl'}}
            self.assertEqual([path.name for path in classic_scenario_paths(assets, entries)], expected)
            (assets / 'alternate.btl').unlink()
            with self.assertRaisesRegex(FileNotFoundError, 'alternate.btl'):
                classic_scenario_paths(assets, entries)

    def test_rejects_non_scenario_and_outside_paths(self):
        with tempfile.TemporaryDirectory() as directory:
            for name in ('../custom.btl', 'C:\\custom.btl', 'maps.bin'):
                with self.subTest(name=name), self.assertRaises(ValueError):
                    classic_scenario_paths(Path(directory), {'first.btl': {'file': 'first.btl', 'file2': name}})


if __name__ == '__main__':
    unittest.main()
