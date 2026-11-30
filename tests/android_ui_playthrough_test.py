import re
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from android_ui_playthrough import Playthrough


class FinalContinuationTest(unittest.TestCase):
    def runner(self, states):
        class Client:
            def __init__(self):
                self.states = iter(states)

            def command(self, operation):
                assert operation == "state", "The final wait must never send a player action"
                return {"state": next(self.states)}

        runner = object.__new__(Playthrough)
        runner.client = Client()
        return runner

    def state(self, **changes):
        result = dict(busy=False, presenting=False, starting=False, ai=True, prompt=0, ended=-1)
        result.update(changes)
        return result

    @patch("android_ui_playthrough.time.sleep")
    def test_idle_ai_callbacks_continue_until_settled_victory(self, sleep):
        won = self.state(ai=False, ended=1)
        runner = self.runner([self.state(), self.state(busy=True), self.state(presenting=True), won])
        self.assertEqual(runner.wait_victory(), won)

    @patch("android_ui_playthrough.time.sleep")
    def test_winning_snapshot_waits_for_its_animation(self, sleep):
        won = self.state(ai=False, ended=1)
        runner = self.runner([self.state(ended=1, presenting=True), won])
        self.assertEqual(runner.wait_victory(), won)

    def test_prompt_human_turn_and_defeat_are_not_automatically_accepted(self):
        for state in [self.state(prompt=3), self.state(ai=False), self.state(ended=0)]:
            with self.subTest(state=state):
                runner = self.runner([state])
                with self.assertRaises(RuntimeError):
                    runner.wait_victory()

    @patch("android_ui_playthrough.time.sleep")
    @patch("android_ui_playthrough.time.monotonic", side_effect=[0, 0, 181])
    def test_unfinished_ai_times_out_instead_of_passing(self, clock, sleep):
        with self.assertRaises(TimeoutError):
            self.runner([self.state()]).wait_victory()

    def test_display_snapshot_tile_fields_matches_native_visual_tile(self):
        repo = Path(__file__).resolve().parents[1]
        cpp = (repo / "android/native_game.cpp").read_text(encoding="utf-8")
        java = (repo / "android/java/org/ew4/rebuild/DisplaySnapshot.java").read_text(encoding="utf-8")
        m_cpp = re.search(r"using\s+VisualTile\s*=\s*std::array<int,\s*(\d+)>", cpp)
        m_java = re.search(r"static\s+final\s+int\s+TILE_FIELDS\s*=\s*(\d+)\s*;", java)
        self.assertIsNotNone(m_cpp, "VisualTile stride definition missing in android/native_game.cpp")
        self.assertIsNotNone(m_java, "TILE_FIELDS constant missing in DisplaySnapshot.java")
        self.assertEqual(int(m_java.group(1)), int(m_cpp.group(1)))


if __name__ == "__main__":
    unittest.main()
