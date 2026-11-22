"""Verify V3.2 M3 historical random doctrines, dynamic diplomacy, conserved coalition aid, commander synergy attribution, and idempotent honors."""
import argparse
import csv
from pathlib import Path
import subprocess


def read_tsv(path: Path) -> list[dict[str, str]]:
    with path.open(encoding="utf8", newline="") as stream:
        return list(csv.DictReader(stream, delimiter="\t"))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("game", "assets", "output"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)

    def run_world(name: str, seat: str, seed: str, commands: str) -> Path:
        script = args.output / f"{name}.txt"
        script.write_text(commands.strip() + "\n", encoding="ascii")
        dest = args.output / name
        res = subprocess.run(
            [str(args.game), "world-scene", str(args.assets), seat, seed, str(script), str(dest), "world1805-theater.btl"],
            text=True, capture_output=True,
        )
        if res.returncode != 0:
            raise RuntimeError(f"{name} failed:\n{res.stderr}")
        return dest

    def resume_world(name: str, checkpoint: Path, commands: str) -> Path:
        script = args.output / f"{name}.txt"
        script.write_text(commands.strip() + "\n", encoding="ascii")
        dest = args.output / name
        res = subprocess.run(
            [str(args.game), "resume-world-scene", str(args.assets), str(checkpoint), str(script), str(dest)],
            text=True, capture_output=True,
        )
        if res.returncode != 0:
            raise RuntimeError(f"{name} failed:\n{res.stderr}")
        return dest

    # 1. Multi-seed opening doctrine divergence (1805 / 1812 / 1815) + deterministic 1815 replay parity.
    france_cmd = "frame before 6572 6572\nnext\nframe r2 6572 6572\nnext\nframe r3 6572 6572"
    dirs_by_seed = {}
    doctrines_by_seed = {}
    for seed in ("1805", "1812", "1815"):
        dest = run_world(f"france-{seed}", "0", seed, france_cmd)
        dirs_by_seed[seed] = dest
        doctrines_by_seed[seed] = (dest / "doctrines.tsv").read_text(encoding="utf8")

        joint_rows = read_tsv(dest / "joint-decisions.tsv")
        online = [r for r in joint_rows if r["record_kind"] == "online_prediction"]
        if not online:
            raise AssertionError(f"seed {seed}: expected online_prediction rows in joint-decisions.tsv")
        if not any(r.get("doctrine") and r.get("commander_attribution") for r in online):
            raise AssertionError(f"seed {seed}: expected doctrine and commander_attribution in joint-decisions.tsv")

    if len(set(doctrines_by_seed.values())) < 2:
        raise AssertionError("Expected multi-seed StrategyRandom divergence across 1805/1812/1815 openings")

    dest_1815_b = run_world("france-1815-replay", "0", "1815", france_cmd)
    if (dest_1815_b / "doctrines.tsv").read_text(encoding="utf8") != doctrines_by_seed["1815"]:
        raise AssertionError("Replaying identical seed 1815 altered doctrines.tsv")
    cmp_res = subprocess.run(
        [
            str(args.game),
            "compare-world-saves",
            str(args.assets),
            str(dirs_by_seed["1815"] / "r2.ew4save"),
            str(dest_1815_b / "r2.ew4save"),
            "--same-checkpoint",
        ],
        text=True, capture_output=True,
    )
    if cmp_res.returncode != 0:
        raise RuntimeError(f"Deterministic seed 1815 checkpoint parity failed:\n{cmp_res.stderr}")

    # 2. Natural coalition subsidy activity across seeds + Haiti (seat 31) conserved diplomatic breakthrough.
    aid_events_seen = 0
    for seed in ("1805", "1812", "1815"):
        events = read_tsv(dirs_by_seed[seed] / "diplomacy-events.tsv")
        aid_events_seen += sum(1 for ev in events if int(ev["aid_money"]) > 0 or int(ev["aid_industry"]) > 0)
    if aid_events_seen == 0:
        raise AssertionError("Expected AI coalition subsidy transfers during live multi-round 1805 world play")

    hai_dest = run_world(
        "haiti-subsidy",
        "31",
        "1815",
        "frame r1 20995 20995\n"
        "aid 1 31 24 8 2\n"
        "frame aided 20995 20995\n"
        "next\n"
        "frame r2 20995 20995\n"
        "next\n"
        "frame r3 20995 20995",
    )
    hai_obs = {r["frame"]: r for r in read_tsv(hai_dest / "observations.tsv")}
    if int(hai_obs["aided"]["money"]) - int(hai_obs["r1"]["money"]) != 24:
        raise AssertionError("British subsidy did not credit exact 24 money to Haiti treasury")
    if int(hai_obs["aided"]["industry"]) - int(hai_obs["r1"]["industry"]) != 8:
        raise AssertionError("British subsidy did not credit exact 8 industry to Haiti treasury")
    if int(hai_obs["aided"]["local_money"]) - int(hai_obs["r1"]["local_money"]) < 24:
        raise AssertionError("Caribbean focus theater budget did not receive credited British subsidy")

    hai_events = read_tsv(hai_dest / "diplomacy-events.tsv")
    if not any(
        ev["actor_a"] == "1" and ev["actor_b"] == "31" and ev["reason"] == "recurring_coalition_subsidy"
        for ev in hai_events
    ):
        raise AssertionError("Expected multi-round recurring coalition subsidy event on Round 2")

    hai_honors = read_tsv(hai_dest / "honors.tsv")
    if not any(
        h["country"] == "1" and h["award_id"] == "orig_coalition_solidarity_order" and h["provenance"] == "game_original"
        for h in hai_honors
    ):
        raise AssertionError("Expected donor coalition solidarity honor with explicit game_original provenance")

    # 3. Atomic diplomatic truce transition & expiration + cold-restart honor idempotency.
    truce_dest = run_world(
        "fra-truce",
        "0",
        "1805",
        "frame r1 6572 6572\n"
        "diplomacy 0 2 truce 3\n"
        "next\n"
        "frame r2 6572 6572\n"
        "next\n"
        "frame r3 6572 6572",
    )
    truce_events = read_tsv(truce_dest / "diplomacy-events.tsv")
    if not any(
        ev["actor_a"] == "0" and ev["actor_b"] == "2" and ev["old_status"] == "war" and ev["new_status"] == "truce"
        for ev in truce_events
    ):
        raise AssertionError("Expected recorded FRA-AUS war -> truce transition")
    if not any(
        ev["actor_a"] == "0" and ev["actor_b"] == "2" and ev["old_status"] == "truce" and ev["new_status"] == "neutral"
        and ev["reason"] == "truce_expired"
        for ev in truce_events
    ):
        raise AssertionError("Expected truce expiration to neutral at round 3")

    resumed_hai = resume_world("haiti-resumed", hai_dest / "aided.ew4save", "frame check 20995 20995\nnext\nframe r2b 20995 20995")
    resumed_honors = read_tsv(resumed_hai / "honors.tsv")
    solidarity_keys = [
        (h["country"], h["commander_id"], h["award_id"])
        for h in resumed_honors
        if h["award_id"] == "orig_coalition_solidarity_order" and h["country"] == "1"
    ]
    if len(solidarity_keys) != 1:
        raise AssertionError(f"Honor idempotency violated across cold resume: {solidarity_keys}")

    cmp_aid = subprocess.run(
        [
            str(args.game),
            "compare-world-saves",
            str(args.assets),
            str(hai_dest / "aided.ew4save"),
            str(resumed_hai / "check.ew4save"),
            "--same-checkpoint",
        ],
        text=True, capture_output=True,
    )
    if cmp_aid.returncode != 0:
        raise RuntimeError(f"Cold-resume Haiti parity check failed:\n{cmp_aid.stderr}")

    print("Theater diplomacy & honors passed: multi-seed doctrines, conserved Haiti subsidy, atomic truce expiry, and cold-restart idempotency.")


if __name__ == "__main__":
    main()
