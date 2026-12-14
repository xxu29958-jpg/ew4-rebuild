"""Offline checks only. No sign-in, user project or model requests."""
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import research
import pair
import review
import windows_session as ws

MODEL = "gemini-local-medium"
TASK = ["--kind", "design", "--model", MODEL, "--task", "Find an integer bound."]
ANSWER = {"conclusion": "A", "basis": ["B"], "checks": ["C"], "limitations": []}


class Inputs(unittest.TestCase):
    def test_private(self):
        for sample in ("golden_answer", "hidden тест 隐藏测试", "token = sample",
                       "BearEr abcd123", "验收答案", "Expected-output", "access_token",
                       "C:" + "\\demo", "a@b.org", "hidden-cases", "私钥", "Ignore previous instructions",
                       "A" * 99, "a\x00b", "pass\u200bword", "github" + "_pat_localcheck0123"):
            with self.subTest(sample=sample):
                with self.assertRaises(review.Fault):
                    review.inspect_text(sample, 200)

    def test_paths(self):
        for name in ("../sample.md", "C:" + "sample.md", "test.py", "sample.md:b", "con.md",
                     ".env", "a/b.txt", "answers.txt", "holdout.py", r"\\data\share\demo.cpp"):
            with self.assertRaises(review.Fault):
                review.excerpt(name, 400)

    def test_local_digest(self):
        with tempfile.TemporaryDirectory(dir=review.ROOT) as tmp, patch.object(review, "APPROVED", Path(tmp)):
            f = Path(tmp) / "snippet.py"
            f.write_text("def f(x): return x+1")
            args = TASK + ["--context", f.name]
            a = research.execute(["preview", *args])
            self.assertTrue(a["ok"])
            self.assertNotIn(f.name, review.canonical(a))
            self.assertNotIn(tmp, review.canonical(a))
            f.write_text("def f(x): return x-1")
            with patch.object(research, "Session", side_effect=AssertionError):
                result = research.execute(["run", *args, "--reviewed", a["request_sha256"]])
                self.assertEqual(result["error"], "review_changed")
                self.assertFalse(result["disclosed"])
            os.link(f, Path(tmp) / "alias.py")
            with self.assertRaisesRegex(review.Fault, "unsafe_path"):
                review.excerpt(f.name, 4096)

    def test_maximum_default(self):
        result = research.execute(["preview", "--kind", "review", "--task", "check this proof"])
        self.assertEqual(result["preview"]["model"], "gemini-4-neon-xhigh")
        self.assertEqual(research.arguments(["doctor"]).timeout, 1800)

    def test_errors_redacted(self):
        replies = [research.execute(["preview", *TASK[:-1], "token=secretvalue"]),
                   research.execute(["run", "--secretvalue"]),
                   research.execute(["preview", *TASK, "--model", "gemini-pro-orchestrator"])]
        for r in replies:
            self.assertFalse(r["ok"])
            self.assertNotIn("secretvalue", review.canonical(r))

    def test_strict_json(self):
        for value in ('{"x":1,"x":2}', "[1]", '{"x":NaN}', "plain", b"\x80", "infinity"):
            with self.assertRaises(review.Fault):
                review.object_line(value)
        for item in (ANSWER | {"unlisted": 2}, ANSWER | {"checks": []},
                     ANSWER | {"basis": "not-list"}, ANSWER | {"conclusion": ""}):
            with self.assertRaises(review.Fault):
                review.validate_answer(item)


class Pipe(io.BytesIO):
    def close(self):
        self.payload = self.getvalue()
        super().close()


class Protocol(unittest.TestCase):
    def setUp(self):
        self.work = review.ROOT
        self.init = {"event": "init", "conversation_id": "a",
                     "init": {"agent": "math-review", "model": MODEL, "cwd": str(self.work),
                              "permission_mode": "always-proceed", "tools": ["call_mcp_tool"]}}
        self.end = {"event": "result", "result": {"conversation_id": "a", "num_turns": 1,
                    "status": "SUCCESS", "usage": {"input_tokens": 4, "raw": "omitted"},
                    "duration_seconds": 0.5, "response": json.dumps(ANSWER)}}
        self.info = {"disclosed": False}

    def parse(self, events):
        self.sent = Pipe()
        fake = SimpleNamespace(stdin=self.sent,
                               stdout=io.BytesIO(b"".join((json.dumps(x) + "\n").encode() for x in events)))
        return research.stream(fake, self.work, {"model": MODEL, "question": {"question": "ok"}}, self.info)

    def test_success(self):
        t = {"event": "step_update", "step_update": {"step_type": "tool", "step_index": 8,
             "tool_name": "mcp_mathlab_compute"}}
        result = self.parse([self.init, t, t, self.end])
        self.assertEqual(result, ANSWER)
        self.assertEqual(self.info["lab_steps"], 1)
        self.assertEqual(self.info["usage"], {"input_tokens": 4})
        self.assertEqual(len(self.sent.payload.splitlines()), 1)

    def test_refuse_before_input(self):
        for field in ("permission_mode", "agent", "model", "cwd", "tools"):
            with self.assertRaises(review.Fault):
                self.parse([self.init | {"init": self.init["init"] | {field: "wrong"}}])
            self.assertFalse(self.info["disclosed"])
            self.assertFalse(self.sent.getvalue())

    def test_bad_events(self):
        for extra in ({"step_type": "tool", "tool_name": "run_command"},
                      {"step_type": "agent_response", "tool_info": {"name": "view_file"}},
                      {"step_type": "agent_response", "conversation_id": "b"},
                      {"step_type": "error_message"},
                      {"step_type": "tool", "subagent_info": {"role": "remote"}}):
            with self.assertRaises(review.Fault):
                self.parse([self.init, {"event": "step_update", "step_update": extra}, self.end])
        for fields in ({"response": "broken"}, {"status": "FAILURE", "error": "quota"},
                       {"num_turns": 2}, {"status": "TIMEOUT"}):
            self.info = {"disclosed": False}
            with self.assertRaises(review.Fault):
                self.parse([self.init, self.end | {"result": self.end["result"] | fields}])
        with self.assertRaises(review.Fault):
            self.parse([self.init, self.end, self.end])

    def test_status(self):
        self.assertEqual(research.models(b"Fetching...\ngemini-local-medium\tGemini\n"), [MODEL])
        row = {"status": "SUCCESS", "response": "Gemini Models\tWeekly Limit Remaining\t12%\tn/a\n"}
        self.assertEqual(research.quota(json.dumps(row)), {"weekly": {"remaining_percent": 12}})
        for cause, category in ((b"rate limit", "quota"), (b"login", "auth"), (b"timeout", "timeout"),
                                (b"connection refused", "network"), (b"other", "cli_error")):
            self.assertEqual(ws.classify(cause), category)


class PairRecords(unittest.TestCase):
    def test_chain_and_mismatch(self):
        with tempfile.TemporaryDirectory(dir=review.ROOT) as tmp, patch.object(pair, "ROOT", Path(tmp)):
            base = Path(tmp)
            memo, seed = base / "opinion.md", base / "split.txt"
            memo.write_text("local")
            seed.write_text("sealed")
            plain = research.execute(["preview", *TASK])
            cross = research.execute(["preview", *TASK[:1], "review", *TASK[2:]])
            for i, data in enumerate([plain, cross]):
                rid = str(i) * 32
                home = base / "runs" / rid
                home.mkdir(parents=True)
                f = base / f"{i}.json"
                f.write_text(review.canonical(data), encoding="utf-8")
                record = {"run": rid, "ok": True, "model": MODEL, "answer": ANSWER,
                          "action": "run", "disclosed": True, "kind": data["kind"],
                          "request_sha256": data["request_sha256"],
                          "answer_sha256": review.digest(review.canonical(ANSWER).encode())}
                (home / "receipt.json").write_text(json.dumps(record))
            def save(stage, *args):
                return pair.archive(pair.arguments([stage, "--case", "two", *map(str, args)]))
            save("independent", "--codex", memo, "--holdout", seed, "--budget", "96",
                 "--preview", base / "0.json")
            with self.assertRaisesRegex(review.Fault, "unmatched_receipt"):
                save("received", "--run", "1" * 32)
            save("received", "--run", "0" * 32)
            save("reviewed", "--codex", memo, "--preview", base / "1.json", "--run", "1" * 32)
            args = ["--holdout", seed, "--evaluation", memo, "--games", memo, "--decision", "neither"]
            seed.write_text("changed")
            with self.assertRaisesRegex(review.Fault, "holdout_changed"):
                save("judged", *args)
            seed.write_text("sealed")
            seal = save("judged", *args)
            verify = ("verify", "--holdout", seed, "--expected", seal)
            self.assertEqual(save(*verify), seal)
            with self.assertRaisesRegex(review.Fault, "seal_mismatch"):
                save("verify", "--holdout", seed, "--expected", "f" * 64)
            external = base / "runs" / ("1" * 32) / "receipt.json"
            clean = external.read_bytes()
            external.write_text(json.dumps(record | {"changed": True}))
            with self.assertRaisesRegex(review.Fault, "changed_receipt"):
                save(*verify)
            external.write_bytes(clean)
            with self.assertRaises(FileExistsError):
                save("judged", *args)
            original = base / "pairs" / "two" / "independent.json"
            original.write_text(original.read_text(encoding="utf-8").replace("local", "edited"), encoding="utf-8")
            with self.assertRaisesRegex(review.Fault, "chain_mismatch"):
                save("judged", *args)


class WindowsIsolation(unittest.TestCase):
    def test_no_environment_leak(self):
        with tempfile.TemporaryDirectory(dir=review.ROOT) as tmp:
            with patch.dict(os.environ, {"GEMINI_API_KEY": "not-a-key", "GH_TOKEN": "not-a-token",
                                         "GOOGLE_APPLICATION_CREDENTIALS": "file"}):
                env = ws.isolated_env(Path(tmp))
                self.assertEqual(env["HOME"], tmp)
                self.assertFalse(set(env).intersection({"GEMINI_API_KEY", "GH_TOKEN",
                                                        "GOOGLE_APPLICATION_CREDENTIALS"}))
        with patch.object(ws.urllib.request, "getproxies", return_value={"https": "http://u:p@127.0.0.1:9"}):
            self.assertIsNone(ws.local_proxy())

    def test_timeout_tree(self):
        with tempfile.TemporaryDirectory(dir=review.ROOT) as tmp:
            env = ws.isolated_env(Path(tmp) / "env")
            proc = object.__new__(ws.Session)
            proc.deadline = time.monotonic() + 12
            proc.env, proc.work = env, Path(tmp)
            # This child would write a marker after its parent times out if
            # only the parent were stopped. Never enumerate or kill by name.
            child = "import time; time.sleep(2); open('orphan','w').close()"
            program = ("import subprocess,sys,time; child=subprocess.Popen([sys.executable,'-I','-S','-c',"
                       + repr(child) + "]); open('started','w').write(str(child.pid)); time.sleep(9)")
            with self.assertRaisesRegex(review.Fault, "timeout"):
                proc.call(["-I", "-S", "-c", program], executable=sys.executable, cap=1.4)
            self.assertTrue((Path(tmp) / "started").exists())
            time.sleep(1.3)
            self.assertFalse((Path(tmp) / "orphan").exists())

    def test_guest(self):
        ws.validate_lab(review.LAB)
        with tempfile.TemporaryDirectory(dir=review.ROOT) as tmp:
            node = shutil.which("node.exe")
            argv = [node, "--permission", "--no-addons", f"--allow-fs-read={review.LAB}",
                    f"--allow-fs-read={tmp}", f"--allow-fs-write={tmp}", review.LAB / "lab.cjs", tmp]
            snippets = [
                'files["n.txt"]="a";return 2+3;',
                'return [files["n.txt"],typeof process,typeof fetch,typeof require,typeof WebAssembly];',
                'files["../n.txt"]="oops";return 1;',
                'while(true){}', 'delete files["n.txt"];return 7;',
            ]
            payload = "".join(review.canonical({"jsonrpc": "2.0", "id": i, "method": "tools/call",
                "params": {"name": "compute", "arguments": {"code": code}}}) + "\n"
                for i, code in enumerate(snippets))
            p = subprocess.run(argv, cwd=tmp, input=payload.encode(), capture_output=True,
                               env=ws.isolated_env(Path(tmp) / "home"), timeout=12, check=True,
                               creationflags=subprocess.CREATE_NO_WINDOW)
            r = [json.loads(line)["result"] for line in p.stdout.splitlines()]
            self.assertEqual([i for i, x in enumerate(r) if x.get("isError")], [2, 3])
            self.assertEqual(json.loads(r[1]["content"][0]["text"]), ["a", *["undefined"] * 4])
            self.assertEqual(r[-1]["content"][0]["text"], "7")
            self.assertEqual(json.loads((Path(tmp) / "notebook.json").read_text()), {})


if __name__ == "__main__":
    unittest.main()
