"""Exercise the supervisor with synthetic clocks and local files only."""
from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import natural_1805 as runner
import soak_report as audit

ENTRY_HEADER = "step\tround\tseat\tphase\tsector\tcity\tsource\tlanding\trole\tvanguard\treserve\tunit\n"
EXCHANGE_HEADER = ("step\tround\tseat\tsource\ttarget\tdefender\tactor\tvictim\tapplied"
                   "\tactor_hp\tvictim_hp\tactor_loss\tvictim_loss\n")


class NaturalTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.exe = self.root / "ew4-playthrough.exe"
        self.exe.write_bytes(b"non-executable fixture")
        self.sha = audit.digest(self.exe)
        self.disk = dict(scratch_free_bytes=40 * 2**30, system_free_bytes=30 * 2**30, low=[])
        self.windows = self.root / "TheaterDesk.exe"
        self.windows.write_bytes(b"Windows client fixture")
        self.android = self.root / "1805.apk"
        self.android.write_bytes(b"Android client fixture")
        self.proof = dict(native_head="1" * 40, release="final", candidate_1805=True,
                          enhanced_theater_operators="11", apk_sha256=audit.digest(self.android),
                          exe_sha256=audit.digest(self.windows), observer_sha256=self.sha)

    def test_gate(self):
        manifest = self.root / "build.json"
        manifest.write_text('{"release":"candidate"}', encoding="utf-8")
        with self.assertRaises(ValueError):
            runner.run_final(manifest, self.root)
        build = "1" * 40
        receipt = self.root / "proof"
        files = {role: dict(path=f.name, sha256=audit.digest(f)) for role, f in
                 (("observer", self.exe), ("windows", self.windows), ("android", self.android))}
        assets = {}
        for name in runner.ASSETS:
            path = self.root / name
            path.parent.mkdir(exist_ok=True)
            path.write_bytes(b"test")
            assets[name] = audit.digest(path)

        def bind(proof):
            receipt.write_text(json.dumps(proof), encoding="utf-8-sig")
            files["activation"] = dict(path=receipt.name, sha256=audit.digest(receipt))
            manifest.write_text(json.dumps(dict(release="final", build=build, operators="11", asset_root=".",
                                               assets=assets, **files)), encoding="utf-8")

        for bad in (dict(self.proof, release="preview"), {k: v for k, v in self.proof.items() if k != "release"},
                    dict(self.proof, observer_sha256="a" * 64), dict(self.proof, native_head="0" * 40),
                    dict(self.proof, enhanced_theater_operators="00")):
            bind(bad)
            with patch.object(runner, "preflight", side_effect=AssertionError("unexpected launch")), \
                    self.assertRaises(ValueError):
                runner.run_final(manifest, self.root)
        desktop = files["windows"]
        files["windows"] = files["observer"]
        bind(dict(self.proof, exe_sha256=self.sha))
        with self.assertRaisesRegex(ValueError, "distinct"):
            runner.frozen(manifest)
        files["windows"] = desktop
        bind(self.proof)
        self.assertEqual(runner.frozen(manifest)[1], self.exe.resolve())
        output = self.root / "recording"
        with patch.object(runner, "preflight", return_value=(self.root, self.disk)), \
                patch.object(runner.os, "O_TEMPORARY", 0, create=True), \
                patch.object(runner, "awake_time", return_value=0), \
                patch.object(runner, "run_games", return_value="fixture"), redirect_stdout(io.StringIO()):
            self.assertFalse(runner.run_final(manifest, output))
        self.assertEqual((output / "activation.json").read_bytes(), receipt.read_bytes())
        self.assertTrue(audit.audit(output)["frozen"])
        begin = json.loads((output / "timeline.jsonl").read_text(encoding="utf-8").splitlines()[0])
        self.assertEqual(begin["disk"], self.disk)
        (self.root / audit.SCENARIO).write_bytes(b"changed")
        with self.assertRaises(ValueError):
            runner.frozen(manifest)

    def test_disk_margins_and_trigger_volume(self):
        gb = 2**30
        for startup, a, b in ((False, 32, 20), (True, 38, 23)):
            for x, y, low in ((1, 1, []), (0, 1, ["scratch"]), (1, 0, ["system"]),
                              (-1, -1, ["scratch", "system"])):
                scratch, system = a * gb + x, b * gb + y
                with patch.dict(runner.os.environ, {"SystemDrive": "C:"}), \
                        patch.object(runner.shutil, "disk_usage", side_effect=[
                            Mock(free=scratch), Mock(free=system)]) as read:
                    measured = runner.disk_snapshot(self.root, startup=startup)
                self.assertEqual(read.call_count, 2)
                self.assertEqual(measured, dict(scratch_free_bytes=scratch, system_free_bytes=system,
                                               scratch_floor_bytes=a * gb, system_floor_bytes=b * gb, low=low))

    def test_disk_floor_event_between_and_during_games(self):
        ok = self.disk
        low = dict(ok, system_free_bytes=20 * 2**30, low=["system"])
        for during in (False, True):
            messages = []
            turns = [ok, low] if during else [low]
            proc = Mock(returncode=1)
            proc.poll.return_value = None
            with tempfile.TemporaryDirectory() as tmp, \
                    patch.object(runner, "disk_snapshot", side_effect=turns), \
                    patch.object(runner.sp, "CREATE_NO_WINDOW", 0, create=True), \
                    patch.object(runner.sp, "BELOW_NORMAL_PRIORITY_CLASS", 0, create=True), \
                    patch.object(runner.sp, "Popen", return_value=proc) as start:
                end = runner.run_games(Path(tmp), self.exe, self.root, self.sha, lambda: (1, 1),
                                       lambda k, **data: messages.append((k, data)))
            self.assertEqual(end, "space_floor")
            self.assertEqual([k for k, _ in messages], ["game_start", "space_floor"] if during else ["space_floor"])
            self.assertEqual(messages[-1][1]["disk"], low)
            self.assertEqual(start.call_count, int(during))
            self.assertEqual(proc.terminate.call_count, int(during))

    def test_stop(self):
        for elapsed, disk, reason in (((10, 10), False, "space_floor"),
                                      ((100, 10), True, "sleep_or_time_discontinuity"),
                                      ((86400, 86400), True, "deadline_current_game_incomplete")):
            proc = Mock()
            proc.poll.return_value = None
            with patch.object(runner, "disk_snapshot", return_value={"low": [] if disk else ["scratch"]}):
                self.assertEqual(runner.monitor(proc, self.root, lambda: elapsed, Mock(), 2), reason)
            proc.terminate.assert_called_once()
            proc.wait.assert_called_once()

    def test_opening_before_long_game(self):
        # A snapshot row is written only after the C++ checkpoint has closed.
        (self.root / "exchanges.tsv").write_text(EXCHANGE_HEADER, encoding="utf-8")
        (self.root / "guarded-entries.tsv").write_text(ENTRY_HEADER, encoding="utf-8")
        valid = dict(ver=29, human_seat=2, player_won=None)
        for save in (None, dict(valid, human_seat=0), dict(valid, player_won=False), valid):
            proc, emit = Mock(returncode=0), Mock()
            proc.poll.side_effect = [None, None, None, 0, 0]
            with patch.object(runner, "disk_snapshot", return_value=self.disk), \
                    patch.object(runner, "last_round", side_effect=[0, 1, 2]), \
                    patch.object(runner, "sample", return_value={"peak": 40}), \
                    patch.object(audit, "_decode_ew4save_summary", return_value=save) as decode:
                reason = runner.monitor(proc, self.root, lambda: (10, 10), emit, 2)
            decode.assert_called_once_with(self.root / "initial.ew4save")
            if save == valid:
                self.assertEqual(reason, "game_end")
                proc.terminate.assert_not_called()
                self.assertEqual(emit.call_args.kwargs["opening_version"], 29)
                self.assertEqual(emit.call_args.kwargs["disk"], self.disk)
            else:
                self.assertEqual(reason, "opening_save_verification_failed")
                proc.terminate.assert_called_once()
                self.assertEqual(emit.call_count, 1)  # No attempt to decode a partial opening.

    def test_observer_must_publish_entry_log_before_opening(self):
        (self.root / "exchanges.tsv").write_text(EXCHANGE_HEADER, encoding="utf-8")
        for contents in (None, "", "seat\tunit\n", ENTRY_HEADER.rstrip()):
            if contents is not None:
                (self.root / "guarded-entries.tsv").write_text(contents, encoding="utf-8")
            proc = Mock(returncode=0)
            proc.poll.side_effect = [None, None, 0, 0]
            with patch.object(runner, "disk_snapshot", return_value=self.disk), \
                    patch.object(runner, "last_round", return_value=1), \
                    patch.object(runner, "sample", return_value={"peak": 40}), \
                    patch.object(runner, "verify_opening", return_value=29):
                self.assertEqual(runner.monitor(proc, self.root, lambda: (10, 10), Mock(), 2),
                                 "observer_evidence_failed", contents)
            proc.terminate.assert_called_once()

    def test_game_finishing_before_first_poll(self):
        name, _, _ = audit.schedule(0)
        for header in (None, "", "broken\n", ENTRY_HEADER):
            with tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                folder = root / name
                folder.mkdir()
                (folder / "exchanges.tsv").write_text(EXCHANGE_HEADER, encoding="utf-8")
                for file in ("initial.ew4save", "final.ew4save"):
                    (folder / file).write_bytes(b"fixture")
                if header is not None:
                    (folder / "guarded-entries.tsv").write_text(header, encoding="utf-8")
                def finish(*args, stdout, **kwargs):
                    stdout.write(b'{"player_won":false,"round":12}\n')
                    return Mock(returncode=0)
                events = []
                with patch.object(runner, "disk_snapshot", return_value=self.disk), \
                        patch.object(runner.sp, "CREATE_NO_WINDOW", 0, create=True), \
                        patch.object(runner.sp, "BELOW_NORMAL_PRIORITY_CLASS", 0, create=True), \
                        patch.object(runner.sp, "Popen", side_effect=finish), \
                        patch.object(runner, "monitor", return_value="game_end"), \
                        patch.object(runner, "verify_saves") as check:
                    result = runner.run_games(root, self.exe, root, self.sha,
                                              Mock(side_effect=[(0, 0), (audit.DAY, audit.DAY)]),
                                              lambda kind, **fields: events.append((kind, fields)))
                self.assertEqual([k for k, _ in events], ["game_start", "game_end"])
                if header == ENTRY_HEADER:
                    self.assertEqual(result, "deadline")
                    self.assertEqual(events[-1][1]["entry_sha256"], audit.digest(folder / "guarded-entries.tsv"))
                    self.assertEqual(events[-1][1]["exchange_sha256"], audit.digest(folder / "exchanges.tsv"))
                    check.assert_called_once()
                else:
                    self.assertEqual(result, "observer_evidence_failed")
                    self.assertNotIn("entry_sha256", events[-1][1])

    def test_clock_and_partial_game(self):
        path = self.root / "timeline.jsonl"
        events = []

        def add(kind, t, **values):
            events.append(dict(event=kind, wall_s=t, awake_s=t, **values))

        def verify():
            path.write_text("".join(json.dumps(r) + "\n" for r in events), encoding="utf-8")
            with patch.object(audit, "evaluate", return_value={"terminal": True}):
                return audit.audit(self.root)["final_run_verified"]

        receipt = self.root / "activation.json"
        receipt.write_text(json.dumps(self.proof), encoding="utf-8")
        clients = dict(windows=self.proof["exe_sha256"], android=self.proof["apk_sha256"],
                       activation=audit.digest(receipt))
        add("begin", 0, sha256=self.sha, build="1" * 40, release="final", operators="11",
            manifest_sha256=self.sha, client_hashes=clients)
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
        # A closed observer can still produce a valid terminal save. Without
        # the candidate-only stream this cannot qualify the final run.
        self.assertFalse(verify())
        events[2]["entry_sha256"] = self.sha
        self.assertFalse(verify())
        events[2]["exchange_sha256"] = self.sha
        self.assertTrue(verify())
        receipt.unlink()
        self.assertFalse(verify())
        receipt.write_text(json.dumps(dict(self.proof, release="preview")), encoding="utf-8")
        self.assertFalse(verify())
        clients["activation"] = audit.digest(receipt)
        self.assertFalse(verify())
        receipt.write_text(json.dumps(self.proof), encoding="utf-8")
        self.assertFalse(verify())
        clients["activation"] = audit.digest(receipt)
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

    def test_unit_balance_includes_the_terminal_snapshot(self):
        (self.root / "commands.tsv").write_text("step\tround\tseat\tkind\n", encoding="utf-8")
        path = self.root / "rounds.tsv"
        table = ("round\tseat\tcountry\tdefeated\tcities\tstrength\tfood\tgold\tindustry\tunits\tunits_created\tunits_removed\n"
                 "16\t0\tfra\t0\t1\t120\t5\t6\t7\t37\t0\t0\n"
                 "16\t2\taus\t0\t2\t100\t8\t9\t1\t12\t0\t0\n"
                 "17\t0\tfra\t0\t1\t120\t5\t6\t7\t39\t3\t1\n"
                 "17\t2\taus\t0\t2\t100\t8\t9\t1\t11\t0\t1\n"
                 "17\t0\tfra\t0\t1\t120\t5\t6\t7\t40\t3\t2\n")
        path.write_text(table, encoding="utf-8")
        review = audit.review_window(self.root, 17)
        self.assertEqual(review["unit_balance"], dict(checked=3, mismatches=0, examples=[]))
        self.assertEqual([r["units"] for r in review["openings"] if r["country"] == "fra"], [39])
        path.write_text(table.replace("40\t3\t2", "40\t3\t1"), encoding="utf-8")
        bad = audit.review_window(self.root, 17)["unit_balance"]
        self.assertEqual(bad["mismatches"], 1)
        self.assertEqual(bad["examples"], [dict(round=17, seat=0, previous=39, created=3, removed=1, current=40)])

    def test_guarded_entries(self):
        # Same source and destination as the ordinary move in surge_pending_move_resume.
        (self.root / "rounds.tsv").write_text("round\tcountry\n", encoding="utf-8")
        commands = self.root / "commands.tsv"
        header = "step\tround\tseat\tkind\tsource\ttarget\n"
        move = "2\t1\t0\t1\t15\t17\n"
        commands.write_text(header + move, encoding="utf-8")
        self.assertIsNone(audit.review_window(self.root, 1)["guarded_entries"])
        path = self.root / "guarded-entries.tsv"
        columns = ENTRY_HEADER
        submit = "1\t1\t0\tsubmitted\t0\t17\t15\t17\tcapture\t2\t1\t1\n"
        apply = "2\t1\t0\tapplied\t0\t17\t15\t17\tcapture\t2\t1\t1\n"

        def review(body):
            path.write_text(columns + body, encoding="utf-8")
            return audit.review_window(self.root, 1, audit.digest(path))["guarded_entries"]

        self.assertEqual(review(""), [])
        self.assertTrue(review(submit + apply)[0]["arrived"])
        screen = (submit + apply).replace("17\t15", "16\t15").replace("capture", "screen")
        self.assertEqual(review(screen)[0]["role"], "screen")
        self.assertFalse(review(submit + apply[:-2] + "3\n")[0]["arrived"])
        rejected = apply.replace("applied", "rejected")[:-2] + "0\n"
        self.assertFalse(review(submit + rejected)[0]["arrived"])
        for bad in (submit, apply, submit + submit, submit + apply + apply,
                    submit + apply.replace("applied", "rejected"), submit + apply.replace("15", "14"),
                    submit[:-2] + "7\n" + apply, submit + apply.rstrip()[:-1]):
            with self.assertRaises(ValueError):
                review(bad)
        with self.assertRaises(ValueError):
            audit.review_window(self.root, 1, "0" * 64)
        for wrong in ("", move.replace("17", "16"), move.replace("\t1\t15", "\t3\t15")):
            commands.write_text(header + wrong, encoding="utf-8")
            with self.assertRaises(ValueError):
                review(submit + apply)

    def test_exchange_identity_and_reciprocal_attacks(self):
        turns = ("round\tseat\tcountry\tdefeated\tcities\tstrength\tfood\tgold\tindustry\tunits\tunits_created\tunits_removed\n"
                 "1\t0\tfra\t0\t1\t100\t5\t6\t7\t1\t0\t0\n"
                 "1\t2\taus\t0\t2\t100\t8\t9\t1\t2\t0\t0\n")
        (self.root / "rounds.tsv").write_text(turns, encoding="utf-8")
        ledger = self.root / "unit-lineage.tsv"
        units = ("unit_identity\tcountry\tbattles_fought\n"
                 "11\t2\t2\n12\t0\t2\n13\t2\t2\n14\t0\t2\n")
        ledger.write_text(units, encoding="utf-8")
        header = "step\tround\tseat\tkind\tsource\ttarget\n"
        commands = ("2\t40\t2\tattack\t3\t4\n4\t40\t2\t3\t5\t4\n"
                    "5\t40\t0\t10\t7\t3\n6\t41\t0\t3\t7\t5\n7\t121\t2\t3\t5\t7\n")
        (self.root / "commands.tsv").write_text(header + commands, encoding="utf-8")
        self.assertIsNone(audit.review_window(self.root, 121)["combat"])
        path = self.root / "exchanges.tsv"
        one = "2\t40\t2\t3\t4\t0\t11\t12\t1\t50\t38\t4\t10\n"
        two = "4\t40\t2\t5\t4\t0\t13\t12\t1\t70\t28\t0\t28\n"
        other = "5\t40\t0\t7\t3\t2\t14\t11\t1\t100\t46\t5\t46\n"
        rejected = "6\t41\t0\t7\t5\t2\t14\t13\t0\t95\t70\t0\t0\n"
        late = "7\t121\t2\t5\t7\t0\t13\t14\t1\t70\t95\t70\t2\n"
        body = one + two + other + rejected + late

        def review(lines):
            path.write_text(EXCHANGE_HEADER + lines, encoding="utf-8")
            return audit.review_window(self.root, 121, exchange_sha256=audit.digest(path))["combat"]

        result = review(body)
        self.assertEqual((result["applied"], result["rejected"]), (4, 1))
        early, end = result["pairs"]
        self.assertEqual((early["window"], early["a"], early["b"], early["both_initiated"]), ("1-40", "fra", "aus", 1))
        self.assertEqual(early["b_to_a"], dict(attacks=2, direct_loss=38, counter_loss=4,
                                             target_kills=1, attacker_deaths=0, shared_targets=1))
        self.assertEqual((end["window"], end["both_initiated"], end["b_to_a"]["attacker_deaths"]), ("121+", 0, 1))
        self.assertEqual(result["last_50"][0]["b_to_a"]["attacks"], 1)
        self.assertEqual(result["last_50"][0]["a_to_b"]["attacks"], 0)
        for broken in (units.replace("12\t0\t2", "12\t2\t2"), units.replace("14\t0\t2", "14\t0\t1"),
                       units + "15\t2\t1\n", units + "12\t0\t2\n"):
            ledger.write_text(broken, encoding="utf-8")
            with self.subTest(ledger=broken), self.assertRaises(ValueError):
                review(body)
        ledger.write_text(units, encoding="utf-8")
        # Removing both the command and its matching exchange must not hide a fight.
        (self.root / "commands.tsv").write_text(header + commands.split("\n", 1)[1], encoding="utf-8")
        with self.assertRaises(ValueError):
            review(body[len(one):])
        (self.root / "commands.tsv").write_text(header + commands, encoding="utf-8")
        for bad in (body[:-len(late)], one + body, body + late, body.replace(one, two), body.rstrip(),
                    body.replace("38\t4\t10", "38\t4\t0"),
                    body.replace(other, other.replace("14\t11", "12\t11")),
                    body.replace(late, late.replace("13\t14", "13\t11")),
                    body.replace("38\t4\t10", "38\t4\t39"),
                    body.replace("4\t0\t11\t12", "4\t2\t11\t12"),
                    body.replace("70\t0\t0", "70\t0\t1"),
                    body.replace("4\t0\t11\t12", "4\t8\t11\t12"),
                    body.replace("4\t0\t11\t12", "4\t0\t12\t12")):
            with self.subTest(record=bad), self.assertRaises(ValueError):
                review(bad)
        with self.assertRaises(ValueError):
            audit.review_window(self.root, 121, exchange_sha256="f" * 64)

    def test_missing_exchange_header_stops_early(self):
        (self.root / "guarded-entries.tsv").write_text(ENTRY_HEADER, encoding="utf-8")
        for header in (None, "", "step\tactor\n", EXCHANGE_HEADER.rstrip()):
            if header is not None:
                (self.root / "exchanges.tsv").write_text(header, encoding="utf-8")
            proc = Mock(returncode=0)
            proc.poll.side_effect = [None, None, 0]
            with patch.object(runner, "disk_snapshot", return_value=self.disk), \
                    patch.object(runner, "last_round", return_value=1), \
                    patch.object(runner, "sample", return_value={}), \
                    patch.object(runner, "verify_opening", return_value=29):
                self.assertEqual(runner.monitor(proc, self.root, lambda: (10, 10), Mock(), 2),
                                 "observer_evidence_failed")
            proc.terminate.assert_called_once()

    def test_no_terminal_witness(self):
        (self.root / "initial.ew4save").write_bytes(b"bad")
        with self.assertRaises(ValueError):
            audit.evaluate(self.root, 2, 9, {"result": {"player_won": False}, "initial_sha256": "0" * 64})
        with self.assertRaises(ValueError):
            audit.verify_saves(self.root, 2, {"result": {"player_won": None}})

    def test_opening_cannot_replace_terminal_witness(self):
        first = self.root / "initial.ew4save"
        last = self.root / "final.ew4save"
        first.write_bytes(b"opening")
        last.write_bytes(b"end")
        record = dict(initial_sha256=audit.digest(first), terminal_sha256=audit.digest(last),
                      result=dict(player_won=False, round=40))
        opening = dict(ver=29, human_seat=2, player_won=None)
        terminal = dict(opening, **record["result"])
        with patch.object(audit, "_decode_ew4save_summary", side_effect=[opening, terminal]):
            audit.verify_saves(self.root, 2, record)
        for bad in (None, opening, dict(terminal, player_won=True), dict(terminal, round=41),
                    dict(terminal, human_seat=1)):
            with patch.object(audit, "_decode_ew4save_summary", side_effect=[opening, bad]):
                with self.assertRaises(ValueError):
                    audit.verify_saves(self.root, 2, record)


if __name__ == "__main__":
    unittest.main()
