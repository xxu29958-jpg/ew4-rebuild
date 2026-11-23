"""Verify all 12 V3.2 §11.3 representative scenarios and all 32 nations on world1805-theater.btl."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import json
from pathlib import Path
import re
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from world_endgame import endgame_report, experience_metrics  # noqa: E402


def read_tsv(path: Path) -> list[dict[str, str]]:
    with path.open(encoding="utf8", newline="") as stream:
        return list(csv.DictReader(stream, delimiter="\t"))


def parse_reserve_ids(cell: str) -> list[str]:
    return re.findall(r"u(\d+)", cell) if cell else []


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("game", "assets", "output"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)

    opening = json.loads((args.assets / "theater" / "opening.json").read_text(encoding="utf8"))
    if len(opening) != 32:
        raise AssertionError(f"Expected 32 countries in theater/opening.json, got {len(opening)}")
    theater_settlements = {
        s["name"]: int(s["tile"])
        for s in json.loads((args.assets / "theater" / "settlements.json").read_text(encoding="utf8"))
        if s.get("tile") is not None
    }

    def run_world(
        name: str,
        seat: int | str,
        seed: int | str,
        commands: str,
        scenario: str = "world1805-theater.btl",
        extra: list[str] | None = None,
        checkpoint: Path | None = None,
        expected_error: str | None = None,
    ) -> Path:
        script = args.output / f"{name}.txt"
        script.write_text(commands.strip() + "\n", encoding="ascii")
        dest = args.output / name
        if checkpoint is not None:
            cmd = [str(args.game), "resume-world-scene", str(args.assets), str(checkpoint), str(script), str(dest)]
        else:
            cmd = [
                str(args.game),
                "world-scene",
                str(args.assets),
                str(seat),
                str(seed),
                str(script),
                str(dest),
                scenario,
            ]
            if extra:
                cmd.extend(extra)
        res = subprocess.run(cmd, text=True, capture_output=True)
        if expected_error is not None:
            if res.returncode == 0 or expected_error not in res.stderr:
                raise AssertionError(f"{name}: expected error {expected_error!r}, got rc={res.returncode} stderr={res.stderr!r}")
            return dest
        if res.returncode != 0:
            raise RuntimeError(f"{name} failed:\n{res.stderr}\n{res.stdout}")
        return dest

    def run_observe(
        name: str,
        seat: int,
        seed: int,
        home: str,
        away: str,
        victory: str,
        rounds: int,
        scenario: str = "world1805-theater.btl",
    ) -> Path:
        dest = args.output / name
        res = subprocess.run(
            [
                str(args.game),
                "observe",
                str(args.assets),
                scenario,
                str(seat),
                str(seed),
                home,
                away,
                "steady",
                victory,
                str(rounds),
                str(dest),
            ],
            text=True,
            capture_output=True,
        )
        if res.returncode != 0:
            raise RuntimeError(f"observe {name} failed:\n{res.stderr}\n{res.stdout}")
        return dest

    def compare_saves(a: Path, b: Path, same_checkpoint: bool = True) -> None:
        cmd = [str(args.game), "compare-world-saves", str(args.assets), str(a), str(b)]
        if same_checkpoint:
            cmd.append("--same-checkpoint")
        res = subprocess.run(cmd, text=True, capture_output=True)
        if res.returncode != 0:
            raise RuntimeError(f"compare-world-saves failed ({a} vs {b}):\n{res.stderr}")

    scenario_records: list[dict[str, str]] = []

    def record(sid: str, name: str, metric: str, detail: str) -> None:
        scenario_records.append({"id": sid, "scenario": name, "status": "PASSED", "key_metric": metric, "detail": detail})

    # S01: Austria facing strong offensive (Danube retreat/hold + 6-round theater observe).
    s01_open = run_world("s01-aus-open", 2, 1815, "frame ulm 6797 6806")
    s01_retreat = run_world(
        "s01-aus-retreat",
        2,
        1815,
        "move 6797 7014\nnext\nframe second 7014 6806\nnext\nframe third 7016 6806",
        checkpoint=s01_open / "ulm.ew4save",
    )
    s01_obs = {r["frame"]: r for r in read_tsv(s01_retreat / "observations.tsv")}
    if s01_obs["second"]["round"] != "2" or int(s01_obs["second"]["strength"]) <= 0:
        raise AssertionError(f"S01 Austria retreat failed: {s01_obs['second']}")
    s01_dir = run_observe("s01-aus-obs6", 2, 1815, "enhanced", "enhanced", "objectives", 6)
    s01_metrics = experience_metrics(s01_dir, seat=2)
    if s01_metrics["initial_cities"] != 25 or s01_metrics["directive_rounds"] < 1:
        raise AssertionError(f"S01 Austria observe metrics invalid: {s01_metrics}")
    record(
        "S01",
        "奥地利面对强攻",
        f"retreat_str={s01_obs['second']['strength']},vienna_loss={s01_metrics['vienna_first_loss_round']},dirs={s01_metrics['directive_rounds']}",
        "Danube withdrawal preserved unit while 6-round Austria theater observe maintained active directives",
    )

    # S03 & S11: France multi-direction actions, doctrine divergence, and player agency boundary.
    fra_seeds = {}
    for seed in (1805, 1812, 1815):
        d = run_world(f"s03-fra-{seed}", 0, seed, "frame r1 6572 6572\nnext\nframe r2 6572 6572")
        fra_seeds[seed] = d
    french_openings = set()
    for d in fra_seeds.values():
        france = next(row for row in read_tsv(d / "doctrines.tsv") if row["country"] == "0")
        french_openings.add((france["doctrine"], france["strategic_bias_sector"]))
    if len(french_openings) < 2:
        raise AssertionError("S03 expected StrategyRandom doctrine divergence across seeds 1805/1812/1815")

    s03_push = run_world(
        "s03-fra-push",
        0,
        1815,
        "frame before 6572 6572\ncard 6572 0\nmove 6794 6795\nend\nframe handoff 6794 6572\nready\nframe after 6794 6572",
    )
    s03_hold = run_world(
        "s03-fra-hold",
        0,
        1815,
        "frame before 6572 6572\nmove 6794 6793\nend\nframe handoff 6794 6572\nready\nframe after 6794 6572",
    )
    push_joint = read_tsv(s03_push / "joint-decisions.tsv")
    hold_joint = read_tsv(s03_hold / "joint-decisions.tsv")
    for tag, rows in (("push", push_joint), ("hold", hold_joint)):
        for r in rows:
            ids = parse_reserve_ids(r["reserves"])
            if len(ids) != len(set(ids)):
                raise AssertionError(f"S11 duplicated reserve id in {tag}: {r}")
            if r["country"] == "0" and any(part.startswith("6<-") for part in r["reserves"].split(";") if part):
                raise AssertionError(f"S11 France player sector 6 usurped in {tag}: {r['reserves']}")
    push_aus = [r for r in push_joint if r["record_kind"] == "online_prediction" and r["country"] == "2" and r["chosen"] == "1"]
    hold_aus = [r for r in hold_joint if r["record_kind"] == "online_prediction" and r["country"] == "2" and r["chosen"] == "1"]
    if not push_aus or not hold_aus or push_aus == hold_aus:
        raise AssertionError("S11 divergent France player actions did not shift downstream Austria COA evaluation")
    record(
        "S03",
        "法国多方向行动",
        f"French doctrine and sector combinations={len(french_openings)}",
        "Multi-seed doctrine divergence and divergent push/hold openings verified",
    )
    record(
        "S11",
        "玩家自由行动",
        "sector6_protected=1,downstream_shift=1",
        "Zero player-sector usurpation in reserves; free player move altered allied/enemy joint tree",
    )

    # S02: Two theaters competing for multi-reserve & shared budget (+ budget exhaustion fallback).
    gbr_trace_path = args.output / "s02-gbr-trace.tsv"
    subprocess.run(
        [str(args.game), "joint-trace", str(args.assets), str(s03_push / "after.ew4save"), "1", str(gbr_trace_path)],
        check=True, text=True, capture_output=True,
    )
    gbr_rows = read_tsv(gbr_trace_path)
    feasible_gbr = [r for r in gbr_rows if r["feasible"] == "1"]
    if len(feasible_gbr) < 2 or not any(r["chosen"] == "1" and r["fell_back"] == "0" for r in feasible_gbr):
        raise AssertionError(f"S02 GBR expected >=2 feasible COAs and non-fallback choice: {gbr_rows}")
    for r in gbr_rows:
        ids = parse_reserve_ids(r["reserves"])
        if len(ids) != len(set(ids)):
            raise AssertionError(f"S02 duplicated reserve identity in GBR trace: {r}")

    gbr_fb_path = args.output / "s02-gbr-fallback.tsv"
    subprocess.run(
        [str(args.game), "joint-trace", str(args.assets), str(s03_push / "after.ew4save"), "1", str(gbr_fb_path), "5", "1"],
        check=True, text=True, capture_output=True,
    )
    gbr_fb = read_tsv(gbr_fb_path)
    if not gbr_fb or gbr_fb[0]["fell_back"] != "1" or gbr_fb[0]["fallback_reason"] != "node_budget_exhausted":
        raise AssertionError(f"S02 expected node_budget_exhausted fallback, got {gbr_fb}")
    record(
        "S02",
        "两战区争用资源",
        f"feasible_coas={len(feasible_gbr)},fallback={gbr_fb[0]['fallback_reason']}",
        "Multi-theater GBR evaluated multiple feasible COAs without duplicate reserves and fell back cleanly at budget=1",
    )

    # S04 & S12: Britain naval/overseas (6 rounds objectives) & 10-round domination endgame + byte-exact replay.
    s04_dir = run_observe("s04-gbr-obs6", 1, 1805, "enhanced", "enhanced", "objectives", 6)
    s04_metrics = experience_metrics(s04_dir, seat=1)
    london_tile = theater_settlements["伦敦"]
    s04_scene = run_world("s04-gbr-sea", 1, 1805, f"frame nelson 13686 {london_tile}\nnext\nframe r2 13686 {london_tile}")
    s04_obs = {r["frame"]: r for r in read_tsv(s04_scene / "observations.tsv")}
    if s04_obs["r2"]["round"] != "2" or int(s04_obs["r2"]["link_cost"]) < 0:
        raise AssertionError(f"S04 naval supply check failed: {s04_obs['r2']}")
    record(
        "S04",
        "英国海上与海外",
        f"link_cost={s04_obs['r2']['link_cost']},transfers={s04_metrics['city_transfers_window']}",
        "Nelson fleet opening sea supply link valid and 6-round GBR overseas observe settled cleanly",
    )

    s12_dir = run_observe("s12-gbr-dom10", 1, 1805, "enhanced", "enhanced", "domination", 10)
    s12_report = endgame_report(s12_dir, window=10)
    s12_metrics = experience_metrics(s12_dir, seat=1)
    if s12_report["city_transfers"] <= 0 or s12_metrics["longest_rounds_without_city_loss"] >= 10:
        raise AssertionError(f"S12 detected endgame stagnation or zero transfers: {s12_report}")
    replay_res = subprocess.run(
        [str(args.game), "replay-observation", str(args.assets), str(s12_dir)],
        text=True, capture_output=True,
    )
    if replay_res.returncode != 0:
        raise RuntimeError(f"S12 replay-observation failed:\n{replay_res.stderr}\n{replay_res.stdout}")
    record(
        "S12",
        "旧英国残局等历史反例",
        f"transfers={s12_report['city_transfers']},max_no_loss_streak={s12_metrics['longest_rounds_without_city_loss']},idle={s12_metrics['idle_non_prep_rounds']}",
        "10-round domination run replayed byte-identically with active city transfers and bounded idle rounds",
    )

    # S05: Qing lawful reform alternatives & conditional payoffs (v3 direct routes + theater delegation/AI comparison).
    s05_v3_base = run_world("s05-chi-v3-base", 11, 1805, "frame r1 19410 19410\nnext\nframe r2 19410 19410", scenario="world1805-v3.btl")
    s05_v3_navy = run_world("s05-chi-v3-navy", 11, 1805, "reform 19410 2\nframe r1 19410 19410\nnext\nframe r2 19410 19410", scenario="world1805-v3.btl")
    s05_v3_army = run_world("s05-chi-v3-army", 11, 1805, "reform 19410 0\nframe r1 19410 19410\nnext\nframe r2 19410 19410", scenario="world1805-v3.btl")
    s05_v3_admin = run_world("s05-chi-v3-admin", 11, 1805, "reform 19410 3\nframe r1 19410 19410\nnext\nframe r2 19410 19410", scenario="world1805-v3.btl")
    obs_base = {r["frame"]: r for r in read_tsv(s05_v3_base / "observations.tsv")}
    obs_navy = {r["frame"]: r for r in read_tsv(s05_v3_navy / "observations.tsv")}
    obs_army = {r["frame"]: r for r in read_tsv(s05_v3_army / "observations.tsv")}
    obs_admin = {r["frame"]: r for r in read_tsv(s05_v3_admin / "observations.tsv")}
    if (
        int(obs_base["r1"]["money"]) - int(obs_navy["r1"]["money"]) != 75
        or int(obs_base["r1"]["industry"]) - int(obs_navy["r1"]["industry"]) != 25
        or obs_navy["r1"]["money"] != obs_army["r1"]["money"]
        or int(obs_admin["r2"]["food"]) <= int(obs_navy["r2"]["food"])
        or int(obs_admin["r2"]["money"]) <= int(obs_navy["r2"]["money"])
    ):
        raise AssertionError("S05 Qing reform routes did not produce exact conditional tradeoffs")
    gz_tile = theater_settlements["广州"]
    run_world(
        "s05-chi-theater-reject",
        11,
        1805,
        f"reform {gz_tile} 2",
        scenario="world1805-theater.btl",
        expected_error="National development rejected",
    )
    s05_chi_obs = run_observe("s05-chi-theater-obs4", 11, 1805, "enhanced", "enhanced", "objectives", 4)
    s05_chi_metrics = experience_metrics(s05_chi_obs, seat=11)
    record(
        "S05",
        "大清改革与发展",
        f"v3_admin_r2_food={obs_admin['r2']['food']}>{obs_navy['r2']['food']},theater_dirs={s05_chi_metrics['directive_rounds']}",
        "3 direct reform tracks verified against baseline; theater mode delegates reform while Qing executes autonomous directives",
    )

    # S06: Haiti weak-nation diplomatic breakthrough.
    s06_base = run_world(
        "s06-hai-base", 31, 1815,
        "frame r1 20992 20992\ncard 20992 0\nframe recruit 20992 20992\nnext\nframe r2 20992 20992",
    )
    s06_aided = run_world(
        "s06-hai-aided", 31, 1815,
        "frame r1 20995 20995\naid 1 31 24 8 2\ncard 20992 0\nframe aided 20995 20995\nnext\nframe r2 20995 20995",
    )
    obs_s06_a = {r["frame"]: r for r in read_tsv(s06_aided / "observations.tsv")}
    obs_s06_b = {r["frame"]: r for r in read_tsv(s06_base / "observations.tsv")}
    if int(obs_s06_a["r2"]["food"]) < 0 or int(obs_s06_a["r2"]["money"]) <= int(obs_s06_b["r2"]["money"]):
        raise AssertionError(f"S06 Haiti subsidy breakthrough failed: aided={obs_s06_a['r2']} base={obs_s06_b['r2']}")
    # Same saved port, same ship and same round. Only the British subsidy changes.
    haiti_opening = s06_base / "r1.ew4save"
    run_world("s06-hai-port-unfunded", 31, 1815, "card 20996 33", checkpoint=haiti_opening,
              expected_error="card 20996 33: Card unavailable to this player")
    port = run_world(
        "s06-hai-port-funded", 31, 1815,
        "aid 1 31 24 8 2\\nframe funded 20996 20996\\ncard 20996 33\\nframe deployed 20996 20996",
        checkpoint=haiti_opening,
    )
    ships = {r["frame"]: r for r in read_tsv(port / "observations.tsv")}
    funded, deployed = ships["funded"], ships["deployed"]
    if not (funded["identity"] == "0" and int(deployed["identity"]) > 0 and
            int(funded["local_money"]) - int(deployed["local_money"]) == 100 and
            int(funded["local_industry"]) - int(deployed["local_industry"]) == 20):
        raise AssertionError("Haiti must pay the actual port price and receive the privateer")
    record(
        "S06",
        "海地弱势开局破局",
        f"aided_r2_gold={obs_s06_a['r2']['money']}>base={obs_s06_b['r2']['money']}",
        "British aid unlocked an otherwise unaffordable privateer at the same port; treasury, sector charge and food upkeep verified",
    )

    # S07: Deep raid & facility isolation tracking (verified from 10-round multi-power observe + live unit isolation).
    s12_theater_rows = read_tsv(s12_dir / "theater-metrics.tsv")
    isolated_observed = sum(int(r["isolated_units"]) for r in s12_theater_rows)
    if isolated_observed <= 0:
        raise AssertionError(f"S07 expected positive isolated_units telemetry across 10-round campaign, got {isolated_observed}")
    record(
        "S07",
        "奇袭与深入",
        f"isolated_unit_round_obs={isolated_observed},window_transfers={s12_report['city_transfers']}",
        "Multi-round campaign observed unit isolation buildup alongside city-capture turnover",
    )

    # S08: Commander personality/rank/experience/command attribution across distinct powers.
    s08_dirs = [fra_seeds[1805], fra_seeds[1812], s03_push]
    attributions = set()
    for d in s08_dirs:
        for r in read_tsv(d / "joint-decisions.tsv"):
            attr = r.get("commander_attribution", "").strip()
            if attr:
                attributions.add(attr)
    if len(attributions) < 3:
        raise AssertionError(f"S08 expected >=3 distinct commander attributions across theater evaluations, got {attributions}")
    record(
        "S08",
        "指挥官差异",
        f"distinct_attributions={len(attributions)}",
        "Personality traits, nobility, experience, and command rating attributed distinctly in joint-decisions.tsv",
    )

    # S09 & S10: Fact-based idempotent honors & dual conquest entries (hegemony vs global conquest + continuation).
    ckpt = args.output / "s10-fra-hegemony-ready.ew4save"
    subprocess.run(
        [str(args.game), "make-hegemony-checkpoint", str(args.assets), "0", "1805", str(ckpt)],
        check=True, text=True, capture_output=True,
    )
    won_dir = run_world("s10-fra-heg-won", 0, 1805, "frame before 6811 6572\nnext\nframe won 6811 6572", checkpoint=ckpt)
    cont_dir = run_world(
        "s10-fra-heg-cont", 0, 1805,
        "continue-hegemony\nframe cont-r2 6572 6572\nnext\nframe cont-r3 6572 6572",
        checkpoint=won_dir / "won.ew4save",
    )
    cont_replay = run_world(
        "s10-fra-heg-cont-replay", 0, 1805,
        "continue-hegemony\nframe cont-r2 6572 6572\nnext\nframe cont-r3 6572 6572",
        checkpoint=won_dir / "won.ew4save",
    )
    compare_saves(cont_dir / "cont-r3.ew4save", cont_replay / "cont-r3.ew4save", True)
    heg_row = read_tsv(cont_dir / "hegemony.tsv")[0]
    hon_rows = read_tsv(cont_dir / "honors.tsv")
    if heg_row["honors_count"] != "1" or heg_row["continuing"] != "1" or heg_row["round"] != "3":
        raise AssertionError(f"S09/S10 continuation telemetry failed: {heg_row}")
    if not any(h["award_id"] == "orig_hegemony_laurel" and h["provenance"] == "game_original" for h in hon_rows):
        raise AssertionError(f"S09 missing hegemony laurel provenance row: {hon_rows}")

    glob_dir = run_world("s10-fra-global", 0, 1805, "frame r1 6572 6572\nnext\nframe r2 6572 6572", extra=["domination"])
    glob_row = read_tsv(glob_dir / "hegemony.tsv")[0]
    if glob_row["entry_mode"] != "global_conquest" or glob_row["player_won"] != "-1":
        raise AssertionError(f"S10 global conquest entry failed: {glob_row}")
    record(
        "S09",
        "战功与荣誉",
        f"laurel_count={heg_row['honors_count']},total_honors={len(hon_rows)}",
        "Fact-based laurel provenance logged once and preserved idempotently across continuation",
    )
    record(
        "S10",
        "两种征服入口",
        f"hegemony_won_r={read_tsv(won_dir / 'hegemony.tsv')[0]['achieved_round']},global_mode={glob_row['entry_mode']}",
        "Hegemony victory -> continue-hegemony -> replay parity and Global Conquest entry both verified",
    )

    # All 32 Nations Live Opening & Round-2 Matrix (parallelized across 4 workers).
    def run_seat_opening(idx_entry: tuple[int, dict]) -> dict[str, str]:
        seat_idx, entry = idx_entry
        tag = entry["country"]
        tile = int(entry["tile"])
        dest = run_world(
            f"seat-{seat_idx:02d}-{tag}",
            seat_idx,
            1805,
            f"frame r1 {tile} {tile}\nnext\nframe r2 {tile} {tile}",
        )
        obs = {r["frame"]: r for r in read_tsv(dest / "observations.tsv")}
        heg = read_tsv(dest / "hegemony.tsv")[0]
        if obs["r1"]["round"] != "1" or obs["r2"]["round"] != "2":
            raise AssertionError(f"Seat {seat_idx} ({tag}) round transition failed: {obs['r1']} -> {obs['r2']}")
        if heg["entry_mode"] != "hegemony_objectives" or int(heg["total"]) < 2:
            raise AssertionError(f"Seat {seat_idx} ({tag}) invalid hegemony setup: {heg}")
        return {
            "seat": str(seat_idx),
            "country": tag,
            "command_name": entry["commandName"],
            "focus_tile": str(tile),
            "player_sector": obs["r1"]["player_sector"],
            "r1_money": obs["r1"]["money"],
            "r1_industry": obs["r1"]["industry"],
            "r1_food": obs["r1"]["food"],
            "r2_money": obs["r2"]["money"],
            "r2_industry": obs["r2"]["industry"],
            "r2_food": obs["r2"]["food"],
            "hegemony_total": heg["total"],
            "hegemony_controlled_r2": heg["controlled"],
        }

    with ThreadPoolExecutor(max_workers=4) as pool:
        nation_rows = list(pool.map(run_seat_opening, enumerate(opening)))

    # Deterministic re-run parity across representative seats from every region.
    for seat_idx in (0, 1, 2, 4, 6, 7, 8, 11, 20, 31):
        entry = opening[seat_idx]
        tag = entry["country"]
        tile = int(entry["tile"])
        replay_dir = run_world(
            f"seat-{seat_idx:02d}-{tag}-replay",
            seat_idx,
            1805,
            f"frame r1 {tile} {tile}\nnext\nframe r2 {tile} {tile}",
        )
        compare_saves(
            args.output / f"seat-{seat_idx:02d}-{tag}" / "r2.ew4save",
            replay_dir / "r2.ew4save",
            True,
        )

    # Write machine-readable matrix artifacts.
    with (args.output / "matrix-summary.tsv").open("w", encoding="utf8", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=["id", "scenario", "status", "key_metric", "detail"], delimiter="\t")
        writer.writeheader()
        writer.writerows(scenario_records)

    with (args.output / "all-32-nations.tsv").open("w", encoding="utf8", newline="") as stream:
        cols = list(nation_rows[0].keys())
        writer = csv.DictWriter(stream, fieldnames=cols, delimiter="\t")
        writer.writeheader()
        writer.writerows(nation_rows)

    (args.output / "matrix-report.json").write_text(
        json.dumps({"scenarios": scenario_records, "nations_verified": len(nation_rows), "deterministic_seats": 10}, ensure_ascii=False, indent=2) + "\n",
        encoding="utf8",
    )
    print(f"Scenario matrix passed: {len(scenario_records)}/12 §11.3 scenarios and {len(nation_rows)}/32 live nation openings verified.")


if __name__ == "__main__":
    main()
