import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from validate_reference_round import validate


class RoundSubmissions(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.original = [
            [1, 900, 10, 11, 700],
            [3, 901, 11, 13, 701],
            [4, 46, 20, 21, 702],
            [9, 903, 30, 31, 0],
        ]
        self.actual = [
            [1, 3, 1, -1, 10, 11, 0, 0, 125],
            [1, 3, 3, -1, 11, 13, 0, 0, 125],
            [1, 3, 4, 46, 20, 21, 0, 0, 125],
            [1, 3, 9, -1, 30, 31, 0, 0, 125],
        ]

    def compare(self):
        events = []
        for phase, round_number in (("before", 2), ("after", 3)):
            fields = {"current": [0], "round": [round_number], "rng": [125],
                      "country/0/flags": [1, 2, 0], "country/1/flags": [2 if phase == "before" else 3, 2, 1]}
            events.append(dict(event="position", phase=phase + "-round", map="m", battle="b",
                               rngBefore="125", rngAfter="125", fields=fields))
            snapshot = ["\t".join(map(str, (key, *values))) for key, values in fields.items()]
            (self.root / (phase + ".tsv")).write_text("\n".join(snapshot))
            if phase == "before":
                events.extend(dict(event="submit", country=3, command=command, instant=0, battleRandom="125")
                              for command in self.original)
        witness = self.root / "events.jsonl"
        witness.write_text("\n".join(json.dumps(dict(type="send", payload=event)) for event in events))
        records = ["EW4-SUBMISSIONS\t2", *("\t".join(map(str, ("command", *entry))) for entry in self.actual)]
        (self.root / "commands.tsv").write_text("\n".join(records))
        (self.root / "platform-consumed.tsv").write_text("")
        return validate(witness, self.root)

    def test_live_group_and_only_initialized_command_fields(self):
        self.assertEqual(self.compare()["ai_commands"], 4)

    def test_semantic_mismatches(self):
        for entry, field in ((0, 4), (1, 5), (2, 3), (3, 6), (2, 1), (1, 8), (0, 7)):
            with self.subTest(entry=entry, field=field):
                self.actual[entry][field] += 1
                with self.assertRaisesRegex(ValueError, f"AI submission {entry + 1} differs"):
                    self.compare()
                self.actual[entry][field] -= 1

    def test_missing_reordered_or_unknown_command(self):
        self.actual.reverse()
        with self.assertRaisesRegex(ValueError, "AI submission 1 differs"):
            self.compare()
        self.actual.pop()
        with self.assertRaisesRegex(ValueError, "submission count"):
            self.compare()
        self.original[-1][0] = 99
        with self.assertRaisesRegex(ValueError, "Unsupported AI submission"):
            self.compare()

    def test_observed_empty_round_not_missing_action(self):
        self.original.clear()
        with self.assertRaisesRegex(ValueError, "submission count"):
            self.compare()
        self.actual.clear()
        self.assertEqual(self.compare()["ai_commands"], 0)


if __name__ == "__main__":
    unittest.main()
