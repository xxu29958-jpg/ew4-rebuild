"""Exercise the supervisor with synthetic clocks and local files only."""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import natural_1805 as runner
import soak_report as audit


class NaturalTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.exe = self.root / "ew4-playthrough.exe"
        self.exe.write_bytes(b"non-executable fixture")
        self.sha = audit.digest(self.exe)

    def test_gate(self):
        manifest = self.root / "build.json"
        manifest.write_text('{"release":"candidate"}', encoding="utf-8")
        with self.assertRaises(ValueError):
            runner.run_final(manifest, self.root)
        build = "1" * 40
        receipt = self.root / "proof"
        receipt.write_text(json.dumps(dict(native_head=build, candidate_1805=True,
                           enhanced_theater_operators="11", apk_sha256=self.sha,
                           exe_sha256=self.sha, observer_sha256=self.sha)), encoding="utf-8")
        files = {k: dict(path=self.exe.name, sha256=self.sha) for k in ("observer", "windows", "android")}
        files["activation"] = dict(path=receipt.name, sha256=audit.digest(receipt))
        assets = {}
        for name in runner.ASSETS:
            path = self.root / name
            path.parent.mkdir(exist_ok=True)
            path.write_bytes(b"test")
            assets[name] = audit.digest(path)
        manifest.write_text(json.dumps(dict(release="final", build=build, operators="11", asset_root=".",
                                           assets=assets, **files)), encoding="utf-8")
        self.assertEqual(runner.frozen(manifest)[1], self.exe.resolve())
        (self.root / audit.SCENARIO).write_bytes(b"changed")
        with self.assertRaises(ValueError):
            runner.frozen(manifest)

    def test_stop(self):
        for elapsed, disk, reason in (((10, 10), False, "space_floor"),
                                      ((100, 10), True, "sleep_or_time_discontinuity"),
                                      ((86400, 86400), True, "deadline_current_game_incomplete")):
            proc = Mock()
            proc.poll.return_value = None
            with patch.object(runner, "room", return_value=disk):
                self.assertEqual(runner.monitor(proc, self.root, lambda: elapsed, Mock()), reason)
            proc.terminate.assert_called_once()
            proc.wait.assert_called_once()

    def test_clock_and_partial_game(self):
        path = self.root / "timeline.jsonl"
        events = []

        def add(kind, t, **values):
            events.append(dict(event=kind, wall_s=t, awake_s=t, **values))

        def verify():
            path.write_text("".join(json.dumps(r) + "\n" for r in events), encoding="utf-8")
            with patch.object(audit, "evaluate", return_value={"terminal": True}):
                return audit.audit(self.root)["final_run_verified"]

        add("begin", 0, sha256=self.sha, build="1" * 40, release="final", operators="11",
            manifest_sha256=self.sha, client_hashes=dict(windows=self.sha, android=self.sha, activation=self.sha))
        for i in range(2):
            name, seat, seed = audit.schedule(i)
            add("game_start", i * 30, name=name, seat=seat, seed=seed)
            if i == 0:
                add("game_end", 30)
        for t in range(60, audit.DAY, 60):
            add("sample", t, peak=42)
        add("deadline_current_game_incomplete", audit.DAY)
        self.assertFalse(verify())
        add("finished", audit.DAY, reason="deadline")
        self.assertTrue(verify())
        events[-1]["reason"] = "interrupted"
        self.assertFalse(verify())
        events[-1]["reason"] = "deadline"
        events[0]["release"] = "candidate"
        self.assertFalse(verify())
        events[0]["release"] = "final"
        self.exe.write_bytes(b"different")
        self.assertFalse(verify())
        self.exe.write_bytes(b"non-executable fixture")
        events.pop(42)
        self.assertFalse(verify())

    def test_no_terminal_witness(self):
        (self.root / "initial.ew4save").write_bytes(b"bad")
        with self.assertRaises(ValueError):
            audit.evaluate(self.root, 2, 9, {"result": {"player_won": False}, "initial_sha256": "0" * 64})
        with self.assertRaises(ValueError):
            audit.verify_saves(self.root, 2, {"result": {"player_won": None}})


if __name__ == "__main__":
    unittest.main()
