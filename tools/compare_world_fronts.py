"""Compare national strategies on identical 1805 starts with the actual game executable."""
import argparse
import csv
import itertools
import hashlib
import json
import re
import struct
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from world_endgame import endgame_report, experience_metrics


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("assets", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--seats", type=int, nargs="+", default=[0, 1, 11, 31, 10, 2])
    parser.add_argument("--seeds", type=int, nargs="+", default=[1805, 1812])
    parser.add_argument("--policies", nargs="+", default=["local:local", "enhanced:enhanced"])
    parser.add_argument("--rounds", type=int, default=30)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--victory", choices=["domination", "objectives"], default="domination")
    parser.add_argument("--scenario", default="world1805-v3.btl",
                        choices=("world1805-v3.btl", "world1805-theater.btl"))
    parser.add_argument("--trials", nargs="+", default=["standard"],
                        help="standard or one catalog change per case, such as recruit-gold=125")
    args = parser.parse_args()
    for trial in args.trials:
        if trial != "standard" and not re.fullmatch(r"(?:recruit-gold|city-tax|farm-food)=(?:[0-9]{1,3}|1000)",trial):
            parser.error(f"Invalid trial {trial!r}")
    args.output.mkdir(parents=True, exist_ok=False)
    def digest(path):
        with path.open("rb") as stream:
            return hashlib.file_digest(stream,"sha256").hexdigest()

    scenario_path = args.assets / args.scenario
    format_version, map_id = struct.unpack_from("<2i", scenario_path.read_bytes())
    scenario_dir = {"world1805-theater.btl": "theater", "world1805-v3.btl": "global"}[args.scenario]
    map_assets = args.assets / scenario_dir
    openings = {seat: digest(scenario_path if seat == 0 else map_assets / f"1805-{seat}.btl") for seat in args.seats}
    provenance = {
        "executable_sha256": digest(args.executable),
        "catalog_sha256": digest(args.assets/"combat-catalog.txt"),
        "content_id": (args.assets/"content-id.txt").read_text(encoding="utf-8").strip(),
        "scenario": args.scenario,
        "scenario_sha256": digest(scenario_path),
        "map_id": map_id, "scenario_format": format_version,
        "map_sha256": digest(map_assets / "world1805.bin"),
        "opening_sha256_by_seat": openings,
        "combat_rules": "steady", "victory": args.victory,
        "seats": args.seats, "seeds": args.seeds, "policies": args.policies,
        "trials": args.trials, "rounds": args.rounds,
    }
    (args.output/"batch.json").write_text(json.dumps(provenance,indent=2)+"\n",encoding="utf-8")

    def play(case):
        seat, seed, policies, trial = case
        home, away = policies.split(":")
        folder = args.output / f"{seat:02}-{seed}-{home}-{away}"
        if trial != "standard":
            folder = folder.with_name(folder.name+"-"+trial)
        cmd = [str(args.executable.resolve()), "observe", str(args.assets.resolve()), args.scenario,
               str(seat), str(seed), home, away, "steady", args.victory, str(args.rounds), str(folder)]
        if trial != "standard":
            cmd.append(trial)
        result = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
        folder.with_suffix(".log").write_text(result.stdout+result.stderr, encoding="utf-8")
        if result.returncode:
            return [seat, seed, policies, "failed", *[""]*6, trial, *[""]*6], None
        end = json.loads(result.stdout.strip().splitlines()[-1])
        report = endgame_report(folder)
        if report["observed_steps"] != end["steps"] or report["final_snapshot_round"] != end["round"]:
            raise ValueError(f"Final game record disagrees with the completed run in {folder}")
        report["player_won"] = end["player_won"]
        (folder/"endgame.json").write_text(json.dumps(report,indent=2)+"\n",encoding="utf-8")
        report_w50 = endgame_report(folder, window=50)
        report_w50["player_won"] = end["player_won"]
        (folder/"endgame-window50.json").write_text(json.dumps(report_w50,indent=2)+"\n",encoding="utf-8")
        exp = experience_metrics(folder, seat=seat)
        exp["seat"] = seat
        exp["seed"] = seed
        exp["policies"] = policies
        exp["trial"] = trial
        (folder/"experience-metrics.json").write_text(json.dumps(exp,indent=2)+"\n",encoding="utf-8")
        with (folder/"rounds.tsv").open(encoding="utf-8") as stream:
            rows = list(csv.DictReader(stream,delimiter="\t"))
        seat_rows = [r for r in rows if int(r["seat"]) == seat]
        exchanges = {}
        for row in rows:
            # A lost city can become neutral, so also report both sides separately in the raw log.
            exchanges[int(row["round"])] = exchanges.get(int(row["round"]),0)+int(row["city_losses"])
        longest = streak = 0
        for r in sorted(exchanges)[1:]:
            streak = 0 if exchanges[r] else streak+1
            longest = max(streak,longest)
        orders = [(r["mission"],r["target"]) for r in seat_rows if r["target"] != "-1"]
        final = seat_rows[-1]
        summary_row = [seat, seed, policies, "observed" if end["player_won"] is None else
                "won" if end["player_won"] else "lost",end["round"],seat_rows[0]["cities"],seat_rows[-1]["cities"],
                sum(exchanges.values()),longest,end["steps"],trial,
                sum(int(r["units_created"]) for r in seat_rows),sum(int(r["units_removed"]) for r in seat_rows),
                sum(left != right for left,right in zip(orders,orders[1:])),final["gold"],final["industry"],final["food"]]
        return summary_row, exp

    cases = list(itertools.product(args.seats,args.seeds,args.policies,args.trials))
    if len(set(cases)) != len(cases):
        parser.error("Duplicate experiment")
    exp_rows = []
    with ThreadPoolExecutor(max_workers=args.jobs) as pool, (args.output/"summary.tsv").open(
            "w",encoding="utf-8",newline="") as stream:
        writer = csv.writer(stream,delimiter="\t")
        writer.writerow(["seat","seed","policies","result","round","initial_cities","final_cities",
                         "all_city_losses","longest_rounds_without_city_loss","steps","trial","seat_units_created",
                         "seat_units_removed","seat_order_changes","final_gold","final_industry","final_food"])
        failed = False
        for row, exp in pool.map(play,cases):
            writer.writerow(row)
            stream.flush()
            failed |= row[3] == "failed"
            if exp is not None:
                exp_rows.append(exp)
    if exp_rows:
        exp_cols = [
            "seat", "seed", "policies", "trial", "scenario", "played_rounds",
            "first_effective_contact_round", "first_seat_contact_round", "idle_non_prep_rounds",
            "opening_doctrine", "directive_rounds", "reserve_assignment_rounds", "support_grant_rounds",
            "honors_count", "diplomatic_event_count", "initial_cities", "final_cities",
            "seat_city_gains", "seat_city_losses", "seat_units_created", "seat_units_removed",
            "final_gold", "final_industry", "final_food", "vienna_first_loss_round",
            "city_transfers_window", "longest_rounds_without_city_loss", "cityless_countries_count",
            "planning_p95_us_median", "planning_p95_us_max", "settle_p95_us_median",
            "round_elapsed_ms_median", "round_elapsed_ms_p95",
        ]
        with (args.output / "experience_metrics.tsv").open("w", encoding="utf-8", newline="") as mstream:
            mwriter = csv.writer(mstream, delimiter="\t")
            mwriter.writerow(exp_cols)
            for exp in exp_rows:
                mwriter.writerow([exp.get(col, "") if exp.get(col) is not None else "" for col in exp_cols])
    if failed:
        raise SystemExit("Simulation failures recorded in experiment directory")


if __name__ == "__main__":
    main()
