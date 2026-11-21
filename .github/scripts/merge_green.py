"""Explicit maintainer merge gate for this private repository."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile


def api(path, *flags):
    output = subprocess.check_output(["gh", "api", path, *flags], encoding="utf-8")
    return json.loads(output)


def main(number, merge):
    pulls = "repos/{owner}/{repo}/pulls"
    pr = api(f"{pulls}/{number}")
    if pr["state"] != "open" or pr["draft"] or pr["base"]["ref"] != "main" or pr["mergeable"] is not True:
        raise SystemExit("Expected an open, mergeable, non-draft PR to main")
    head = pr["head"]["sha"]
    base = pr["base"]["sha"]
    runs = api("repos/{owner}/{repo}/actions/workflows/ci.yml/runs", "--method", "GET",
               "-f", "event=pull_request", "-f", f"head_sha={head}")
    run = next((run for run in runs["workflow_runs"]
                if any(link["number"] == number for link in run["pull_requests"])), None)
    if not run or run["conclusion"] != "success" or not any(
            link["number"] == number and link["base"]["sha"] == base and link["head"]["sha"] == head
            for link in run["pull_requests"]):
        raise SystemExit("Game CI has not passed for this PR head and main base")
    jobs = api(f"repos/{{owner}}/{{repo}}/actions/runs/{run['id']}/attempts/{run['run_attempt']}/jobs")
    completed = {job["name"] for job in jobs["jobs"] if job["conclusion"] == "success"}
    if not {"Game rules and player journeys", "Android game code"} <= completed:
        raise SystemExit("Both host gameplay and Android jobs must pass")
    commits = "repos/{owner}/{repo}/git/commits"
    with tempfile.TemporaryDirectory() as directory:
        subprocess.run(["gh", "run", "download", str(run["id"]), "-n", "game-test-results",
                        "--dir", directory], check=True)
        tested_sha = (Path(directory) / "tested-commit.txt").read_text().strip()
    candidate = api(f"{commits}/{tested_sha}")
    if [parent["sha"] for parent in candidate["parents"]] != [base, head]:
        raise SystemExit("PR merge tree has changed; refresh the CI run")
    print(f"Qualified PR #{number}, head {head}, base {base}: {run['html_url']}", flush=True)
    if merge:
        result = api(f"{pulls}/{number}/merge", "--method", "PUT", "-f", f"sha={head}", "-f", "merge_method=merge")
        actual = api(f"{commits}/{result['sha']}")
        if not result["merged"] or actual["tree"] != candidate["tree"] or actual["parents"] != candidate["parents"]:
            raise SystemExit("Merge result differs from the checked tree or parents; inspect main immediately")
        print(f"Merged {result['sha']}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("number", type=int)
    parser.add_argument("--merge", action="store_true", help="merge after checking the current PR")
    args = parser.parse_args()
    main(args.number, args.merge)
