"""Recover completed device journeys for the identical signed upgrade pair."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys


def gh(*args):
    return subprocess.check_output(["gh", *args], text=True)


def require(condition, message):
    if not condition:
        raise SystemExit(message)


run_id = sys.argv[1]
require(run_id.isdecimal(), "A numeric Actions run ID is required")
repo = os.environ["GITHUB_REPOSITORY"]
endpoint = f"repos/{repo}/actions/runs/{run_id}"
run = json.loads(gh("api", endpoint))
require((run["path"], run["head_branch"], run["event"], run["conclusion"]) ==
        (".github/workflows/delivery.yml", "main", "workflow_dispatch", "failure"),
        "Select a failed manual delivery from this repository's main")
subprocess.run(["git", "merge-base", "--is-ancestor", run["head_sha"], "HEAD"], check=True)
subprocess.run(["git", "diff", "--exit-code", run["head_sha"], "HEAD", "--", ".",
                ":!.github/workflows/delivery.yml", ":!.github/scripts/reuse_android_journeys.py",
                ":!tests/android_scene_device.py", ":!tests/field_delivery_scene.py", ":!docs/BUILD.md"], check=True)
attempt = run["run_attempt"]
jobs = json.loads(gh("api", f"{endpoint}/attempts/{attempt}/jobs"))["jobs"]
job, = [job for job in jobs if job["name"] == "Qualify and deliver signed 1805 APK"]
passed = {step["name"] for step in job["steps"] if step["conclusion"] == "success"}
require({"Bind the private draft to tested game sources", "Verify package and extract scenario inputs",
         "Sail the British fleet and cold-resume its position",
         "Fast-forward the last world turn and cold-resume the result"} <= passed,
        "Both natural device journeys and the package checks must have actually passed")
gh("run", "download", run_id, "--repo", repo, "--name", f"android-diagnostic-{attempt}",
   "--dir", "recovered")
britain = Path("recovered/britain")
finale = Path("recovered/finale")
upgrade = json.loads((britain / "upgrade.json").read_text())
old_apk = Path("previous/ew4-independent-dev.apk")
require(old_apk.is_file() and upgrade == {"before": hashlib.sha256(old_apk.read_bytes()).hexdigest(),
        "after": os.environ["APK_SHA256"]}, "The original or upgraded APK differs")


def compare(folder, name, left, right, *args):
    subprocess.run(["build/ew4-playthrough", name, "qualification", folder / (left + ".ew4save"),
                    folder / (right + ".ew4save"), *args], check=True)


compare(britain, "compare-world-command", "sail-before", "sail-after", "move", "13686", "13685")
compare(britain, "compare-world-saves", "saved", "loaded")
compare(finale, "compare-world-saves", "expected-result", "displayed-result")
compare(finale, "compare-world-saves", "expected-result", "restored-result")
for file in ["opening.png", "resumed.png", "fleet-frames.txt", "fleet-memory.txt", "upgrade.json"]:
    shutil.copyfile(britain / file, Path("delivery") / file)
shutil.copyfile(finale / "conquest-result.png", "delivery/conquest-result.png")
with open("delivery/build.txt", "a", encoding="utf8") as receipt:
    receipt.write(f"britain_and_finale={run['html_url']}/attempts/{attempt}\n")
