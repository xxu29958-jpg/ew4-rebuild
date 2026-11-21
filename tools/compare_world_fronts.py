"""Compare national strategies on identical 1805 starts with the actual game executable."""
import argparse
import csv
import itertools
import json
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path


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
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)

    def play(case):
        seat, seed, policies = case
        home, away = policies.split(":")
        folder = args.output / f"{seat:02}-{seed}-{home}-{away}"
        cmd = [str(args.executable.resolve()), "observe", str(args.assets.resolve()), "world1805-v3.btl",
               str(seat), str(seed), home, away, "steady", args.victory, str(args.rounds), str(folder)]
        result = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
        folder.with_suffix(".log").write_text(result.stdout+result.stderr, encoding="utf-8")
        if result.returncode:
            return [seat, seed, policies, "failed", "", "", "", "", "", ""]
        end = json.loads(result.stdout.strip().splitlines()[-1])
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
        return [seat, seed, policies, "observed" if end["player_won"] is None else
                "won" if end["player_won"] else "lost",end["round"],seat_rows[0]["cities"],seat_rows[-1]["cities"],
                sum(exchanges.values()),longest,end["steps"]]

    cases = list(itertools.product(args.seats,args.seeds,args.policies))
    if len(set(cases)) != len(cases):
        parser.error("Duplicate experiment")
    with ThreadPoolExecutor(max_workers=args.jobs) as pool, (args.output/"summary.tsv").open(
            "w",encoding="utf-8",newline="") as stream:
        writer = csv.writer(stream,delimiter="\t")
        writer.writerow(["seat","seed","policies","result","round","initial_cities","final_cities",
                         "all_city_losses","longest_rounds_without_city_loss","steps"])
        failed = False
        for row in pool.map(play,cases):
            writer.writerow(row)
            stream.flush()
            failed |= row[3] == "failed"
    if failed:
        raise SystemExit("Simulation failures recorded in experiment directory")


if __name__ == "__main__":
    main()
