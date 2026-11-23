"""Exercise M2 multi-reserve joint coordination tree, reactive plans, and cold resume (§11.2)."""
import argparse
import csv
from pathlib import Path
import re
import subprocess


def read_tsv(path: Path) -> list[dict[str, str]]:
    with path.open(encoding="utf8", newline="") as stream:
        return list(csv.DictReader(stream, delimiter="\t"))


def parse_reserve_ids(cell: str) -> list[str]:
    if not cell:
        return []
    return re.findall(r"u(\d+)", cell)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("game", "assets", "output"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)

    def run_scene(name: str, commands: str, seat: str = "0", start: Path | None = None) -> tuple[dict[str, dict[str, str]], list[dict[str, str]], Path]:
        script = args.output / f"{name}.txt"
        script.write_text(commands.strip() + "\n", encoding="ascii")
        dest = args.output / name
        cmd = (
            [str(args.game), "resume-world-scene", str(args.assets), str(start), str(script), str(dest)]
            if start
            else [str(args.game), "world-scene", str(args.assets), seat, "1815", str(script), str(dest), "world1805-theater.btl"]
        )
        res = subprocess.run(cmd, text=True, capture_output=True)
        if res.returncode != 0:
            raise RuntimeError(f"{name} failed:\n{res.stderr}\n{res.stdout}")
        obs = {row["frame"]: row for row in read_tsv(dest / "observations.tsv")}
        joint = read_tsv(dest / "joint-decisions.tsv")
        return obs, joint, dest

    # 1. Two divergent France (seat 0) player branches triggering reactive sister/enemy AI coordination.
    push_obs, push_joint, push_dir = run_scene(
        "push-branch",
        """frame before 6572 6572
card 6572 0
move 6794 6795
end
frame handoff 6794 6572
ready
frame after 6794 6572""",
    )
    hold_obs, hold_joint, hold_dir = run_scene(
        "hold-branch",
        """frame before 6572 6572
move 6794 6793
end
frame handoff 6794 6572
ready
frame after 6794 6572""",
    )

    if push_obs["after"]["round"] != "2" or hold_obs["after"]["round"] != "2":
        raise AssertionError("Expected both branches to settle round 1 and return at round 2")
    if push_obs["handoff"]["money"] == hold_obs["handoff"]["money"]:
        raise AssertionError("Expected divergent player spending between push and hold branches")

    # 2. Validate joint-decisions.tsv structure: online_prediction vs offline_settled & zero duplicate reserves.
    for tag, rows in (("push-branch", push_joint), ("hold-branch", hold_joint)):
        online = [r for r in rows if r["record_kind"] == "online_prediction"]
        settled = [r for r in rows if r["record_kind"] == "offline_settled"]
        if not online or not settled:
            raise AssertionError(f"{tag}: missing online_prediction ({len(online)}) or offline_settled ({len(settled)}) rows")
        for r in online + settled:
            ids = parse_reserve_ids(r["reserves"])
            if len(ids) != len(set(ids)):
                raise AssertionError(f"{tag}: duplicated reserve identity in row: {r}")

        # Verify France (country 0) delegated turn never claims player-sector (6) units.
        fra_rows = [r for r in online + settled if r["country"] == "0"]
        if not fra_rows:
            raise AssertionError(f"{tag}: missing France delegated joint rows")
        for r in fra_rows:
            if any(part.startswith("6<-") for part in r["reserves"].split(";") if part):
                raise AssertionError(f"{tag}: France player theater 6 usurped in reserves: {r['reserves']}")

    for scene in (push_dir, hold_dir):
        forecasts = {r["id"]: r for r in read_tsv(scene / "joint-forecasts.tsv")}
        results = read_tsv(scene / "joint-command-results.tsv")
        observed_plies = set()
        for result in results:
            forecast = forecasts[result["id"]]
            if result["unit"] != forecast["unit"] or not forecast["route"]:
                raise AssertionError(f"{scene.name}: order not bound to its forecast actor and route")
            if int(result["round"]) < int(forecast["round"]) or int(result["round"]) > int(forecast["round"]) + int(forecast["eta"]):
                raise AssertionError(f"{scene.name}: result outside forecast horizon")
            if result["applied"] == "1":
                observed_plies.add(forecast["ply"])
            if result["relation"] == "followed_route":
                leg = result["actual_path"].split(",")
                route = forecast["route"].split(",")
                if len(leg) < 2 or not any(route[i:i+len(leg)] == leg for i in range(len(route))):
                    raise AssertionError(f"{scene.name}: claimed route differs from the settled movement")
        if observed_plies != {"2", "3"}:
            raise AssertionError(f"{scene.name}: missing executed orders for a forecast ply")

    # 3. Verify reactive difference between push and hold online predictions.
    push_aus = [r for r in push_joint if r["record_kind"] == "online_prediction" and r["country"] == "2" and r["chosen"] == "1"]
    hold_aus = [r for r in hold_joint if r["record_kind"] == "online_prediction" and r["country"] == "2" and r["chosen"] == "1"]
    push_fra = [r for r in push_joint if r["record_kind"] == "online_prediction" and r["country"] == "0" and r["chosen"] == "1"]
    hold_fra = [r for r in hold_joint if r["record_kind"] == "online_prediction" and r["country"] == "0" and r["chosen"] == "1"]
    if not push_aus or not hold_aus or not push_fra or not hold_fra:
        raise AssertionError("Missing chosen online predictions for France or Austria")
    if push_aus == hold_aus and push_fra == hold_fra:
        raise AssertionError("Player action change did not shift any downstream joint evaluation")

    # 4. Direct joint-trace checks on multi-theater Great Britain (seat 1) and fallback budget limit.
    gbr_trace_path = args.output / "gbr-trace.tsv"
    gbr_res = subprocess.run(
        [str(args.game), "joint-trace", str(args.assets), str(push_dir / "after.ew4save"), "1", str(gbr_trace_path)],
        text=True, capture_output=True,
    )
    if gbr_res.returncode != 0:
        raise RuntimeError(f"joint-trace GBR failed: {gbr_res.stderr}")
    gbr_rows = read_tsv(gbr_trace_path)
    feasible_gbr = [r for r in gbr_rows if r["feasible"] == "1"]
    if len(feasible_gbr) < 2:
        raise AssertionError(f"Expected >= 2 feasible COAs for multi-theater GBR, got {len(feasible_gbr)}")
    if not any(r["chosen"] == "1" and r["fell_back"] == "0" for r in feasible_gbr):
        raise AssertionError("Expected GBR to choose a feasible non-fallback joint COA")
    for r in gbr_rows:
        ids = parse_reserve_ids(r["reserves"])
        if len(ids) != len(set(ids)):
            raise AssertionError(f"GBR trace duplicated reserve identity: {r}")

    fallback_trace_path = args.output / "gbr-fallback.tsv"
    fb_res = subprocess.run(
        [str(args.game), "joint-trace", str(args.assets), str(push_dir / "after.ew4save"), "1", str(fallback_trace_path), "5", "1"],
        text=True, capture_output=True,
    )
    if fb_res.returncode != 0:
        raise RuntimeError(f"joint-trace fallback failed: {fb_res.stderr}")
    fb_rows = read_tsv(fallback_trace_path)
    if not fb_rows or fb_rows[0]["fell_back"] != "1" or fb_rows[0]["fallback_reason"] != "node_budget_exhausted":
        raise AssertionError(f"Expected node_budget_exhausted fallback row, got {fb_rows}")

    # 5. Cold save/exit/resume across delegated joint-tree settlement must be bit-identical.
    _, _, resume_dir = run_scene(
        "cold-resume",
        "ready\nframe after 6794 6572",
        start=push_dir / "handoff.ew4save",
    )
    if (push_dir / "after.ew4save").read_bytes() != (resume_dir / "after.ew4save").read_bytes():
        raise AssertionError("Cold-resumed post-joint-settlement save diverges from continuous play")
    cmp_res = subprocess.run(
        [str(args.game), "compare-world-saves", str(args.assets), str(push_dir / "after.ew4save"), str(resume_dir / "after.ew4save"), "--same-checkpoint"],
        text=True, capture_output=True,
    )
    if cmp_res.returncode != 0:
        raise AssertionError(f"compare-world-saves parity failed: {cmp_res.stderr}")

    print("Joint coordination vertical slice passed: multi-COA/adversary/counter traces, reactive replanning, non-duplication, budget fallback, and cold-resume byte parity verified.")


if __name__ == "__main__":
    main()
