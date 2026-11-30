"""world_endgame self-test suite — Part B (Waves 32-40 regressions & real R7 checks)."""
from __future__ import annotations

import json
from pathlib import Path
import struct
import tempfile
from typing import Any, Dict, Tuple

from .cohorts_agency_batch import run_batch_metrics
from .cohorts_skill_replay import compute_replayability_metrics, compute_skill_trace
from .combat_and_endgame import endgame_report
from .experience import experience_metrics
from .io_and_identity import (
    DEFAULT_R7_PRUSSIA_STALEMATE,
    DEFAULT_R7_SEEDS_ROOT,
    DEFAULT_V2_PRUSSIA_LONGGAME,
    _same_campaign_observation,
    records,
)
from .observatory_and_synth import _make_synthetic_case
from .selftest_a import run_selftest_part_a


def _check_comparison_and_command_prefixes(root: Path) -> None:
    game = _make_synthetic_case(root / "comparison-prefix", n_rounds=3)
    complete = experience_metrics(game)
    frames = game / "rounds.tsv"
    rows = frames.read_bytes().splitlines(keepends=True)
    for missing in (1, 2):
        frames.write_bytes(b"".join(rows[:-missing]))
        current = experience_metrics(game)
        assert current["swing_volatility"] is None and current["surge_territorial_coupling"] is None
        assert current["human_apt_p95"] == complete["human_apt_p95"]
    frames.write_bytes(b"".join(rows))
    turns = game / "country-turns.tsv"
    header = b"round\tcountry\tfirst_step\tnext_step\n"
    end = next(r["step"] for r in records(game / "commands.tsv") if r["kind"] == "end")
    for prefix in (header, header + f"1\t0\t0\t{end}\n".encode()):
        turns.write_bytes(prefix)
        current = experience_metrics(game)
        for field in ("human_apt_p95", "high_leverage_decision_ratio", "tactical_entropy", "swing_volatility"):
            assert current[field] is not None and current[field] == complete[field], field
    turns.write_bytes(header + b"1\t1\t0\t10\n")
    contradicted = experience_metrics(game)
    assert contradicted["human_apt_p95"] is None and contradicted["tactical_entropy"] is None


def _check_continuation_identity(root: Path) -> None:
    folders = []
    for donor in (1830, 1831):
        folder = _make_synthetic_case(root / f"fra_s{donor}", seat=0, seed=donor, n_rounds=3)
        folders.append(folder)
        for name in ("final.ew4save", "theater-metrics.tsv", "commands.tsv"):
            (folder / name).unlink()
        turns = folder / "country-turns.tsv"
        turns.write_text("round\tcountry\tfirst_step\tnext_step\telapsed_us\tfocal_seat\tcampaign_seed\tadvisor_seed\trecorded_scenario\n"
                         "1\t1\t0\t19\t100\t0\t\t3001\tworld1805-theater.btl\n", encoding="utf-8")
        sidecar = folder / "experiment.tsv"
        true_meta = "scenario\tseat\tseed\tadvisor_seed\nworld1805-theater.btl\t0\t\t3001\n"
        sidecar.write_text(true_meta, encoding="utf-8")
        (folder / "commands.tsv").write_text("round\tseat\tkind\tsource\ttarget\tdelegated\n", encoding="utf-8")
        partial = experience_metrics(folder)
        assert partial["seat"] == 0 and partial["human_apt_p95"] is None
        assert partial["swing_volatility"] is None and partial["high_leverage_decision_ratio"] is None
        native_commands = "round\tseat\tkind\tsource\ttarget\tdelegated\tfocal_seat\tcampaign_seed\tadvisor_seed\trecorded_scenario\n"
        (folder / "commands.tsv").write_text(native_commands + "1\t1\t15\t1\t1\t1\t0\t\t3001\tworld1805-theater.btl\n",
                                             encoding="utf-8")
        assert experience_metrics(folder)["human_apt_p95"] is None, "AI-only prefix has no player workload evidence"
        sidecar.unlink()
        assert experience_metrics(folder)["seat"] == 0
        try:
            experience_metrics(folder, seat=1)
        except ValueError:
            pass
        else:
            raise AssertionError("Acting Britain cannot become the focal player")
        sidecar.write_text(true_meta.replace("\t0\t\t", f"\t0\t{donor}\t"), encoding="utf-8")
    replay = compute_replayability_metrics(folders)
    assert replay["n_seeds"] == 0 and not replay["cohort_valid"] and replay["distinct_seeds"] == [], replay
    assert len(replay["conflicting_experiment_dirs"]) == 2
    old = _make_synthetic_case(root / "old-layout", seat=0, seed=1805, n_rounds=3)
    new = _make_synthetic_case(root / "new-layout", seat=0, seed=1805, n_rounds=3)
    for name in ("rounds.tsv", "commands.tsv"):
        path = new / name
        header, *rows = path.read_text("utf-8").splitlines()
        rows = [r + "\t0\t1805\t1805\tworld1805-theater.btl" for r in rows]
        header += "\tfocal_seat\tcampaign_seed\tadvisor_seed\trecorded_scenario"
        path.write_text("\n".join([header, *rows]) + "\n", encoding="utf-8")
    assert _same_campaign_observation(old, new), "Recorder metadata must not create a second observation"


def run_selftest_part_b(
    root: Path,
    br_good: Dict[str, Any],
    br_snowball: Dict[str, Any],
    br_offset: Dict[str, Any],
) -> None:
    _check_comparison_and_command_prefixes(root)
    _check_continuation_identity(root)
    # Wave 32 checks: declared skill-trace seed drop & cross-seat same-seed replayability cohort
    st_drop_whole = run_batch_metrics({
        "skill_trace": {
            "seat": 0,
            "seeds": [1805, 1806, 1807],
            "tiers": [
                {"tier_idx": 0, "tier_name": "T0", "case_dirs": [{"seat": 0, "seed": "1805", "score": 100.0}, {"seat": 0, "seed": "1806", "score": 100.0}]},
                {"tier_idx": 1, "tier_name": "T1", "case_dirs": [{"seat": 0, "seed": "1805", "score": 200.0}, {"seat": 0, "seed": "1806", "score": 200.0}]},
            ],
        }
    })["skill_trace"]
    assert st_drop_whole.get("cohort_valid") is False and st_drop_whole["top_vs_bottom"]["win_rate"] is None, st_drop_whole
    st_drop_top = compute_skill_trace([
        (0, "T0", [{"seat": 0, "seed": "1805", "score": 100.0}, {"seat": 0, "seed": "1806", "score": 300.0}]),
        (1, "T1", [{"seat": 0, "seed": "1805", "score": 200.0}]),
    ])
    assert st_drop_top.get("cohort_valid") is False and st_drop_top["top_vs_bottom"]["win_rate"] is None, st_drop_top
    seat2_same_seed = _make_synthetic_case(root / "seat2_1805", seat=2, seed=1805, n_rounds=6)
    seat0_same_seed = _make_synthetic_case(root / "seat0_1805", seat=0, seed=1805, n_rounds=6)
    rep_cross_seat = compute_replayability_metrics([seat0_same_seed, seat2_same_seed])
    assert rep_cross_seat.get("cohort_valid") is False and rep_cross_seat["n_seeds"] == 1 and rep_cross_seat["seat"] is None, rep_cross_seat
    assert rep_cross_seat["focal_captured_city_jaccard_distance"] is None, rep_cross_seat

    # Wave 33 checks: missing cities.tsv, partial theater-metrics.tsv, missing experiment.tsv sidecars, and deterministic JSD
    w33_s1 = _make_synthetic_case(root / "w33_fra_s1805_12r", seat=0, seed=1805, n_rounds=12)
    w33_s2 = _make_synthetic_case(root / "w33_fra_s1807_12r", seat=0, seed=1807, n_rounds=12)
    (w33_s2 / "theater-metrics.tsv").write_text(
        (w33_s2 / "theater-metrics.tsv").read_text(encoding="utf-8").replace("continental_push", "defensive_depth"),
        encoding="utf-8",
    )
    (w33_s2 / "cities.tsv").unlink()
    rep_no_cities = compute_replayability_metrics([w33_s1, w33_s2])
    assert rep_no_cities["focal_captured_city_jaccard_distance"] is None and rep_no_cities["global_city_milestone_levenshtein"] is None
    assert rep_no_cities["doctrine_entropy_retention_ratio"] == 1.0, rep_no_cities
    em_no_cities = experience_metrics(w33_s2, seat=0)
    assert em_no_cities["decisive_breakthrough_rate"] is None and em_no_cities["tactical_entropy"] > 0.90

    w33_s3 = _make_synthetic_case(root / "w33_fra_s1806_12r", seat=0, seed=1806, n_rounds=12)
    (w33_s3 / "theater-metrics.tsv").unlink()
    rep_part_tm = compute_replayability_metrics([w33_s1, w33_s3])
    assert rep_part_tm["doctrine_entropy_retention_ratio"] is None, rep_part_tm
    assert rep_part_tm["entropy_retention_curve"]["R12"]["mean_doctrine_entropy_bits"] is None
    assert rep_part_tm["entropy_retention_curve"]["R12"]["diverse_doctrine_nations"] is None

    w33_noexp_fra = _make_synthetic_case(root / "unseen_fra_s1830_16r", seat=0, seed=1830, n_rounds=6)
    w33_noexp_aus = _make_synthetic_case(root / "unseen_aus_s1830_16r", seat=2, seed=1830, n_rounds=6)
    (w33_noexp_fra / "experiment.tsv").unlink()
    (w33_noexp_aus / "experiment.tsv").unlink()
    rep_noexp = compute_replayability_metrics([w33_noexp_fra, w33_noexp_aus], seat=0)
    assert rep_noexp.get("cohort_valid") is False and rep_noexp["n_seeds"] == 1 and rep_noexp["n_seats"] == 2, rep_noexp
    assert len(rep_noexp["missing_experiment_dirs"]) == 2, rep_noexp

    # Wave 34 checks: missing rounds.tsv in --metrics, stale endgame.json city_transfers ignored, renamed no-exp seed recovery
    w34_norounds = _make_synthetic_case(root / "w34_fra_norounds", seat=0, seed=1807, n_rounds=12)
    (w34_norounds / "rounds.tsv").unlink()
    em_norounds = experience_metrics(w34_norounds, seat=0)
    assert "player_won" in em_norounds and em_norounds["player_won"] is None, em_norounds
    assert em_norounds["initial_cities"] is None and em_norounds["ludii_drama"] is None, em_norounds
    assert em_norounds["city_transfers_window"] is not None and em_norounds["tactical_entropy"] > 0.90, em_norounds
    (w33_s2 / "endgame.json").write_text(json.dumps({"city_transfers": 999, "player_won": False}), encoding="utf-8")
    assert experience_metrics(w33_s2, seat=0)["city_transfers_window"] is None
    (w33_s1 / "endgame.json").write_text(json.dumps({"city_transfers": 999, "player_won": False}), encoding="utf-8")
    assert experience_metrics(w33_s1, seat=0)["city_transfers_window"] != 999
    w34_ren_a = _make_synthetic_case(root / "run_a", seat=0, seed=1830, n_rounds=8)
    w34_ren_b = _make_synthetic_case(root / "run_b", seat=2, seed=1830, n_rounds=8)
    z_1830 = 1830 ^ 0x517CC1B727220A95
    z_1830 = ((z_1830 ^ (z_1830 >> 30)) * 0xBF58476D1CE4E5B9) & ((1 << 64) - 1)
    z_1830 = ((z_1830 ^ (z_1830 >> 27)) * 0x94D049BB133111EB) & ((1 << 64) - 1)
    z_1830 = (z_1830 ^ (z_1830 >> 31)) & ((1 << 64) - 1)
    sr_1830 = (z_1830 + 51 * 0x9E3779B97F4A7C15) & ((1 << 64) - 1)
    synth_init_save = b"EW4CPPS\x00" + b"\x00" * 40 + struct.pack("<QQ", 1830, sr_1830) + b"\x00" * 24
    (w34_ren_a / "initial.ew4save").write_bytes(synth_init_save)
    (w34_ren_b / "initial.ew4save").write_bytes(synth_init_save)
    (w34_ren_a / "experiment.tsv").unlink()
    (w34_ren_b / "experiment.tsv").unlink()
    rep_ren = compute_replayability_metrics([w34_ren_a, w34_ren_b], seat=0)
    assert rep_ren["cohort_valid"] is False and rep_ren["n_seeds"] == 1 and rep_ren["distinct_seeds"] == ["1830"] and len(rep_ren["missing_experiment_dirs"]) == 2, rep_ren

    # Wave 35 checks: W34-1 inherited seat vs CLI --seat, W34-2 transplanted sidecar, W34-4 null theater counters
    em_notm = experience_metrics(w33_s3, seat=0)
    assert (
        em_notm["directive_rounds"] is None
        and em_notm["reserve_assignment_rounds"] is None
        and em_notm["support_grant_rounds"] is None
        and em_notm["opening_doctrine"] is None
    ), em_notm
    (w34_ren_a / "experiment.tsv").write_text("scenario\tseat\tseed\nworld1805-theater.btl\t0\t1830\n", encoding="utf-8")
    (w34_ren_b / "experiment.tsv").write_text("scenario\tseat\tseed\nworld1805-theater.btl\t0\t1831\n", encoding="utf-8")
    rep_stale_sidecar = compute_replayability_metrics([w34_ren_a, w34_ren_b], seat=0)
    assert (
        rep_stale_sidecar["cohort_valid"] is False
        and rep_stale_sidecar["n_seeds"] == 1
        and rep_stale_sidecar["n_seats"] == 2
        and len(rep_stale_sidecar.get("conflicting_experiment_dirs") or []) == 1
    ), rep_stale_sidecar
    br_inherit_conflict = run_batch_metrics(
        {
            "seat": 4,
            "blunder_recovery": [
                {
                    "seed": 1805,
                    "clean_dir": str(w33_s1),
                    "blunder_local_dir": str(w33_s1),
                    "blunder_enhanced_dir": str(w33_s1),
                }
            ],
        },
        cli_seat=0,
    )["blunder_recovery"]
    assert br_inherit_conflict["triplet_valid"] is False and br_inherit_conflict["mean_recovery_elasticity"] is None, br_inherit_conflict
    for bad_exp_spec in (
        {"seat": 0, "experience_runs": [{"dir": str(w33_s1), "seat": 0}]},
        {"seat": 0, "experience_runs": [str(w33_s1)]},
    ):
        try:
            run_batch_metrics(bad_exp_spec, cli_seat=2)
            raise AssertionError("Expected ValueError on conflicting experience_runs CLI --seat")
        except ValueError:
            pass
    # Wave 36 check (W35-4): missing experiment.tsv yields null scenario & vienna_first_loss_round instead of guessing v3 tile 6809
    w36_scen = _make_synthetic_case(root / "w36_scen_transfer", seat=0, seed=1805, n_rounds=6)
    (w36_scen / "experiment.tsv").write_text("scenario\tseat\tseed\nworld1805-theater.btl\t0\t1805\n", encoding="utf-8")
    (w36_scen / "cities.tsv").write_text("round\ttile\tprevious_seat\tnew_seat\n21\t6811\t2\t0\n", encoding="utf-8")
    em_w36_with = experience_metrics(w36_scen)
    assert em_w36_with["scenario"] == "world1805-theater.btl" and em_w36_with["vienna_first_loss_round"] == 21, em_w36_with
    (w36_scen / "experiment.tsv").unlink()
    em_w36_noexp = experience_metrics(w36_scen, seat=0)
    assert em_w36_noexp["scenario"] is None and em_w36_noexp["vienna_first_loss_round"] is None, em_w36_noexp
    # Wave 37 check (W36-3 / W36-4): copied identical campaign in experience_runs rejected; distinct paired tuning accepted
    w37_dup_a = _make_synthetic_case(root / "w37_dup_a", seat=0, seed=1805, n_rounds=6)
    w37_dup_b = _make_synthetic_case(root / "w37_dup_b", seat=0, seed=1805, n_rounds=6)
    try:
        run_batch_metrics({"experience_runs": [str(w37_dup_a), str(w37_dup_b)]})
        raise AssertionError("Expected ValueError on copied duplicate campaign in experience_runs")
    except ValueError as exc_dup:
        assert "Duplicate" in str(exc_dup), exc_dup
    # Wave 38 check (W37-3): CRLF vs LF line-ending conversion on commands.tsv still caught as duplicate
    (w37_dup_b / "commands.tsv").write_bytes((w37_dup_a / "commands.tsv").read_bytes().replace(b"\r\n", b"\n").replace(b"\n", b"\r\n"))
    (w37_dup_a / "commands.tsv").write_bytes((w37_dup_a / "commands.tsv").read_bytes().replace(b"\r\n", b"\n"))
    assert (w37_dup_a / "commands.tsv").read_bytes() != (w37_dup_b / "commands.tsv").read_bytes()
    try:
        run_batch_metrics({"experience_runs": [str(w37_dup_a), str(w37_dup_b)]})
        raise AssertionError("Expected ValueError on CRLF/LF duplicate campaign in experience_runs")
    except ValueError as exc_crlf:
        assert "Duplicate" in str(exc_crlf), exc_crlf
    w37_pair_b = _make_synthetic_case(root / "w37_pair_b", seat=0, seed=1805, n_rounds=6)
    (w37_pair_b / "experiment.tsv").write_text(
        (w37_pair_b / "experiment.tsv").read_text(encoding="utf-8").replace("\tstandard\n", "\tseat-ablate-joint-tree=0\n"),
        encoding="utf-8",
    )
    with (w37_pair_b / "commands.tsv").open("a", encoding="utf-8") as cf_w37:
        cf_w37.write("999\t1\t0\tattack\t6500\t6510\t-1\t-1\tfocus_fire\tfrontline\t0\n")
    res_w37_pair = run_batch_metrics({"experience_runs": [str(w37_dup_a), str(w37_pair_b)]})
    assert len(res_w37_pair["experience_runs"]) == 2

    # Wave 39 W38-4: UTF-8 BOM on commands.tsv / experiment.tsv still decodes identically & rejects duplicate
    w38_bom_b = _make_synthetic_case(root / "w38_bom_b", seat=0, seed=1805, n_rounds=6)
    for bom_fn in ("commands.tsv", "experiment.tsv"):
        raw_bf = (w38_bom_b / bom_fn).read_bytes()
        (w38_bom_b / bom_fn).write_bytes(b"\xef\xbb\xbf" + raw_bf)
    assert list(records(w37_dup_a / "commands.tsv")) == list(records(w38_bom_b / "commands.tsv"))
    assert _same_campaign_observation(w37_dup_a, w38_bom_b)
    try:
        run_batch_metrics({"experience_runs": [str(w37_dup_a), str(w38_bom_b)]})
        raise AssertionError("Expected UTF-8 BOM duplicate experience_runs to raise ValueError")
    except ValueError as exc_bom:
        assert "Duplicate" in str(exc_bom), exc_bom

    # Wave 40 W39-3: interrupted commands.tsv copy (truncated last row) still detected as duplicate
    w39_trunc_b = _make_synthetic_case(root / "w39_trunc_b", seat=0, seed=1805, n_rounds=6)
    trunc_lines = (w39_trunc_b / "commands.tsv").read_bytes().splitlines(keepends=True)
    (w39_trunc_b / "commands.tsv").write_bytes(b"".join(trunc_lines[:-1]))
    assert _same_campaign_observation(w37_dup_a, w39_trunc_b)
    try:
        run_batch_metrics({"experience_runs": [str(w37_dup_a), str(w39_trunc_b)]})
        raise AssertionError("Expected truncated commands.tsv duplicate experience_runs to raise ValueError")
    except ValueError as exc_tr:
        assert "Duplicate" in str(exc_tr), exc_tr
    # Wave 45 W44-1 / W44-3: explicit nullable player_won + whole-snapshot & last-country winner withholding
    w45_win_dir = _make_synthetic_case(root / "w45_winner_witness", seat=0, seed=1805, n_rounds=28, comeback=True, outcome=True)
    w45_win_other = _make_synthetic_case(root / "w45_winner_other", seat=0, seed=1807, n_rounds=28, comeback=True, outcome=True)
    w45_r_lines = (w45_win_dir / "rounds.tsv").read_bytes().splitlines(keepends=True)
    w45_ks = ("player_won", "eventual_winner_seat", "ludii_drama", "max_comeback_deficit", "global_lead_changes_per_30r")
    w45_intact = experience_metrics(w45_win_dir, seat=0)
    assert "player_won" in w45_intact and w45_intact["eventual_winner_seat"] == 0 and w45_intact["ludii_drama"] > 0.0, w45_intact
    for cut_rows in (1, 2):
        (w45_win_dir / "rounds.tsv").write_bytes(b"".join(w45_r_lines[:-cut_rows]))
        m_cut = experience_metrics(w45_win_dir, seat=0)
        b_cut = run_batch_metrics({"experience_runs": [str(w45_win_dir), str(w45_win_other)]})["experience_runs"][0]
        assert all(k in m_cut and m_cut[k] is None for k in w45_ks), (cut_rows, m_cut)
        assert all(k in b_cut and b_cut[k] is None for k in w45_ks), (cut_rows, b_cut)
        assert m_cut["tactical_entropy"] == w45_intact["tactical_entropy"]
    (w45_win_dir / "rounds.tsv").write_bytes(b"".join(w45_r_lines))
    assert experience_metrics(w45_win_dir, seat=0) == w45_intact
    # Wave 46–47 W45-1/3 & W46-1/2/3: empty/partial endgame.json ignored; empty/partial steps.txt & torn EW4CPPS save withhold winner without crashing
    w46_rep_full = json.dumps(endgame_report(w45_win_dir), indent=2).encode("utf-8")
    for bad_eg in (b"", w46_rep_full[: len(w46_rep_full) // 2]):
        (w45_win_dir / "endgame.json").write_bytes(bad_eg)
        assert endgame_report(w45_win_dir)["final_snapshot_round"] == 29
        assert experience_metrics(w45_win_dir, seat=0)["eventual_winner_seat"] is None
    (w45_win_dir / "endgame.json").unlink()
    orig_st_b = (w45_win_dir / "steps.txt").read_bytes()
    orig_fs_b = (w45_win_dir / "final.ew4save").read_bytes()
    for bad_st in (b"", b"56", b"10\n"):
        (w45_win_dir / "steps.txt").write_bytes(bad_st)
        m_bad_st = experience_metrics(w45_win_dir, seat=0)
        assert m_bad_st["tactical_entropy"] is not None
        if bad_st == b"10\n":
            assert m_bad_st["conflict_reasons"] and m_bad_st["eventual_winner_seat"] is None
        else:
            assert m_bad_st["campaign_ended"] is True and m_bad_st["played_rounds"] == 28
    (w45_win_dir / "steps.txt").write_bytes(orig_st_b)
    (w45_win_dir / "final.ew4save").write_bytes(b"EW4CPPS\x00" + b"\x00" * 64)
    assert all(experience_metrics(w45_win_dir, seat=0)[k] is None for k in w45_ks)
    (w45_win_dir / "final.ew4save").write_bytes(orig_fs_b)
    w46_sync = _make_synthetic_case(root / "w46_sync_prefix", seat=0, seed=1805, n_rounds=28, comeback=True)
    (w46_sync / "final.ew4save").unlink()
    (w46_sync / "country-turns.tsv").write_text("round\tcountry\tfirst_step\tnext_step\telapsed_us\n27\t1\t500\t520\t100\n", encoding="utf-8")
    (w46_sync / "timing.tsv").write_bytes(b"".join((w46_sync / "timing.tsv").read_bytes().splitlines(keepends=True)[:-1]))
    (w46_sync / "rounds.tsv").write_bytes(b"".join((w46_sync / "rounds.tsv").read_bytes().splitlines(keepends=True)[:-2]))
    (w46_sync / "commands.tsv").write_bytes(b"".join((w46_sync / "commands.tsv").read_bytes().splitlines(keepends=True)[:-10]))
    (w46_sync / "theater-metrics.tsv").write_bytes(b"".join((w46_sync / "theater-metrics.tsv").read_bytes().splitlines(keepends=True)[:-2]))
    for sync_st in (b"560\n", b"56"):
        (w46_sync / "steps.txt").write_bytes(sync_st)
        m_w46_sync = experience_metrics(w46_sync, seat=0)
        assert all(k in m_w46_sync and m_w46_sync[k] is None for k in w45_ks), m_w46_sync
    # Wave 48 W47-1: cached endgame.json never certifies an incomplete mid-round terminal snapshot (with or without steps.txt)
    w48_mid = root / "w48_mid_round_cache"
    w48_mid.mkdir(parents=True, exist_ok=True)
    (w48_mid / "experiment.tsv").write_text(
        "scenario\tseat\tseed\thuman_policy\topposition_policy\tworld_domination\trevised_combat\tobservation_rounds\tcontent_id\ttuning\n"
        "world1805-theater.btl\t0\t1805\tenhanced\tenhanced\t1\t1\t120\tdev\tstandard\n",
        encoding="utf-8",
    )
    (w48_mid / "rounds.tsv").write_bytes(b"".join((w45_win_dir / "rounds.tsv").read_bytes().splitlines(keepends=True)[:-2]))
    (w48_mid / "endgame.json").write_text(
        json.dumps({"player_won": False, "last_played_round": 28, "final_snapshot_round": 28, "observed_steps": 560, "city_transfers": 5}),
        encoding="utf-8",
    )
    for has_st in (False, True):
        if has_st:
            (w48_mid / "steps.txt").write_text("560\n", encoding="utf-8")
        elif (w48_mid / "steps.txt").exists():
            (w48_mid / "steps.txt").unlink()
        m_w48_s = experience_metrics(w48_mid, seat=0)
        m_w48_b = run_batch_metrics({"experience_runs": [str(w48_mid), str(w45_win_other)]})["experience_runs"][0]
        assert all(k in m_w48_s and m_w48_s[k] is None for k in w45_ks), (has_st, m_w48_s)
        assert all(k in m_w48_b and m_w48_b[k] is None for k in w45_ks), (has_st, m_w48_b)
    # Wave 49 W48-1 & W48-2: older cache never suppresses step-bound terminal round; partial first snapshot preserves command metrics
    w49_rec = _make_synthetic_case(root / "w49_step_bound_r31", seat=0, seed=1805, n_rounds=30, comeback=True)
    (w49_rec / "final.ew4save").unlink()
    w49_base_m = experience_metrics(w49_rec, seat=0)
    assert w49_base_m["observation_censored"] and w49_base_m["eventual_winner_seat"] is None
    (w49_rec / "endgame.json").write_text(
        json.dumps({"player_won": False, "last_played_round": 29, "final_snapshot_round": 29, "observed_steps": 100, "city_transfers": 3}),
        encoding="utf-8",
    )
    assert experience_metrics(w49_rec, seat=0)["eventual_winner_seat"] == w49_base_m["eventual_winner_seat"]
    w49_s31 = _make_synthetic_case(root / "w49_seat31_first_snap", seat=1, seed=1805, n_rounds=10)
    w49_s31_lines = (w49_s31 / "rounds.tsv").read_bytes().splitlines(keepends=True)
    for cut_p in (w49_s31_lines[0] + w49_s31_lines[1][:24], b"".join(w49_s31_lines[:2])):
        (w49_s31 / "rounds.tsv").write_bytes(cut_p)
        m_w49_s = experience_metrics(w49_s31, seat=1)
        m_w49_b = run_batch_metrics({"experience_runs": [str(w49_s31), str(w45_win_other)]})["experience_runs"]
        assert m_w49_s["tactical_entropy"] is not None and m_w49_s["initial_cities"] is None and all(m_w49_s[k] is None for k in w45_ks)
        assert m_w49_b[0]["tactical_entropy"] is not None and m_w49_b[1]["eventual_winner_seat"] == 0
    # Wave 50 W49-2: partial first snapshot where focal seat 0 already appeared + partial/missing initial.ew4save still withholds country fields
    w50_s0_dir = _make_synthetic_case(root / "w50_seat0_first_snap", seat=0, seed=1805, n_rounds=10)
    (w50_s0_dir / "rounds.tsv").write_bytes(b"".join((w50_s0_dir / "rounds.tsv").read_bytes().splitlines(keepends=True)[:2]))
    for w50_ini in (b"EW4CPPS\x00" + b"\x00" * 1016, None):
        if w50_ini is not None:
            (w50_s0_dir / "initial.ew4save").write_bytes(w50_ini)
        elif (w50_s0_dir / "initial.ew4save").exists():
            (w50_s0_dir / "initial.ew4save").unlink()
        m_w50_s0 = experience_metrics(w50_s0_dir, seat=0)
        assert m_w50_s0["final_cities"] is None and m_w50_s0["swing_volatility"] is None and m_w50_s0["tactical_entropy"] is not None, m_w50_s0
    # Wave 51 W50-2: sparse 4-file opening transfer {experiment.tsv, timing.tsv, steps.txt, partial rounds.tsv} withholds country fields
    w51_sp = root / "w51_sparse_opening"
    w51_sp.mkdir(parents=True, exist_ok=True)
    for sp_fn in ("experiment.tsv", "timing.tsv", "steps.txt", "rounds.tsv"):
        (w51_sp / sp_fn).write_bytes((w50_s0_dir / sp_fn).read_bytes())
    m_w51_sp = experience_metrics(w51_sp, seat=0)
    assert m_w51_sp["final_cities"] is None and m_w51_sp["final_gold"] is None and m_w51_sp["played_rounds"] == 10, m_w51_sp
    # Wave 52 W51-1: real EW4CPPS checkpoint !ai_controlled human_seat blocks foreign experiment.tsv seat substitution
    r7_win_1805 = Path(r"D:\Codex-EW4\20261110\v33-algo-excellence\r7-research\asymmetric-paired-ablation\s00_seed1805_seat-ablate-combined-arms")
    if r7_win_1805.is_dir():
        w52_sc = root / "w52_sidecar_seat"
        w52_sc.mkdir(parents=True, exist_ok=True)
        for fn_52 in ("initial.ew4save", "final.ew4save", "rounds.tsv", "timing.tsv", "steps.txt", "country-turns.tsv", "cities.tsv"):
            (w52_sc / fn_52).write_bytes((r7_win_1805 / fn_52).read_bytes())
        (w52_sc / "experiment.tsv").write_text((r7_win_1805 / "experiment.tsv").read_text(encoding="utf-8").replace("\t0\t1805\t", "\t31\t1805\t"), encoding="utf-8")
        try:
            experience_metrics(w52_sc)
            raise AssertionError("Expected ValueError for foreign seat 31 sidecar against seat-0 checkpoint")
        except ValueError as exc_52:
            assert "focal seat 0" in str(exc_52), exc_52
        (w52_sc / "experiment.tsv").unlink()
        assert experience_metrics(w52_sc, seat=0)["eventual_winner_seat"] == 0
        # Wave 53 W52-1: opening-turn R7 commands.tsv prefix (388 B before first numeric AI row) rejects foreign sidecar & wrong --seat
        for sv53 in ("initial.ew4save", "final.ew4save", "country-turns.tsv"):
            (w52_sc / sv53).unlink()
        cmd53_lns = (r7_win_1805 / "commands.tsv").read_bytes().splitlines(keepends=True)
        (w52_sc / "commands.tsv").write_bytes(b"".join(cmd53_lns[:13]))
        assert experience_metrics(w52_sc, seat=0)["seat"] == 0
        for bad53_seat in (7, 31):
            try:
                experience_metrics(w52_sc, seat=bad53_seat)
                raise AssertionError(f"Expected ValueError for seat {bad53_seat} on 388B R7 command prefix")
            except ValueError as exc_53:
                assert "focal seat 0" in str(exc_53), exc_53
        # Wave 54–55 W53-1..3 & W54-1..4: mid-turn country-turns fallback vs save/command witness, v3 map rejection, advisor_seed, uint32 & any-round seed recovery
        from .io_and_identity import _mix64_splitmix, _recover_seed_from_rng
        for u32_s in (0, 1830, 2147483648, 4294967295):
            br_u = u32_s if u32_s < 0x80000000 else ((0xFFFFFFFF00000000 | u32_s) & ((1 << 64) - 1))
            mx_u = _mix64_splitmix((u32_s ^ 0x517CC1B727220A95) & ((1 << 64) - 1))
            sr_u = ((mx_u if mx_u else 0x517CC1B727220A95) + 7 * 0x9E3779B97F4A7C15) & ((1 << 64) - 1)
            assert _recover_seed_from_rng(br_u, sr_u, 1) == str(u32_s), u32_s
        # W54-1: country-turns.tsv R1 first_step==0 fallback rejects foreign seat 31 / explicit seat 7 when saves & player commands are absent
        for fn_rm in ("initial.ew4save", "final.ew4save", "theater-metrics.tsv"):
            (w52_sc / fn_rm).unlink(missing_ok=True)
        (w52_sc / "commands.tsv").write_bytes((r7_win_1805 / "commands.tsv").read_bytes().splitlines(keepends=True)[0])
        (w52_sc / "country-turns.tsv").write_bytes((r7_win_1805 / "country-turns.tsv").read_bytes())
        (w52_sc / "experiment.tsv").write_text((r7_win_1805 / "experiment.tsv").read_text(encoding="utf-8").replace("\t0\t1805\t", "\t31\t1805\t"), encoding="utf-8")
        try:
            experience_metrics(w52_sc)
            raise AssertionError("Expected ValueError for W54-1 foreign seat 31 with header-only commands")
        except ValueError:
            pass
        (w52_sc / "experiment.tsv").unlink()
        try:
            experience_metrics(w52_sc, seat=7)
            raise AssertionError("Expected ValueError for W54-1 explicit seat 7 with header-only commands")
        except ValueError:
            pass
        for rs54 in ("initial.ew4save", "final.ew4save", "commands.tsv"):
            (w52_sc / rs54).write_bytes((r7_win_1805 / rs54).read_bytes())
        (w52_sc / "country-turns.tsv").write_text("round\tcountry\tfirst_step\tnext_step\telapsed_us\n1\t1\t0\t13\t100\n", encoding="utf-8")
        (w52_sc / "experiment.tsv").write_text(
            "scenario\tseat\tseed\tplayer_policy\tenemy_policy\tdomination\tsteady\tobservation_rounds\tcontent\ttuning\tadvisor_seed\n"
            "world1805-theater.btl\t0\t1805\tenhanced\tenhanced\t0\t1\t20\tdev\tstandard\t1806\n",
            encoding="utf-8",
        )
        m_w54_ok = experience_metrics(w52_sc)
        assert m_w54_ok["seat"] == 0 and m_w54_ok["scenario"] == "world1805-theater.btl", m_w54_ok
        (w52_sc / "experiment.tsv").write_text((w52_sc / "experiment.tsv").read_text(encoding="utf-8").replace("world1805-theater.btl", "world1805-v3.btl"), encoding="utf-8")
        try:
            experience_metrics(w52_sc)
            raise AssertionError("Expected ValueError for foreign world1805-v3.btl sidecar on theater checkpoint")
        except ValueError as exc_54m:
            assert "checkpoint scenario world1805-theater.btl" in str(exc_54m), exc_54m
    # Wave 61: multi-ledger & partial-checkpoint completeness witnesses (W60-1, W60-2, W60-3, W60-5)
    w61_dir = _make_synthetic_case(root / "w61_recorded", seat=0, seed=1805, n_rounds=30)
    (w61_dir / "experiment.tsv").write_text(
        (w61_dir / "experiment.tsv").read_text(encoding="utf-8").replace("\tsynth\t", "\t" + ("a" * 64) + "\t"),
        encoding="utf-8",
    )
    (w61_dir / "final.ew4save").write_bytes(b"EW4CPPS\x00" + b"\x00" * 1016)
    r_lines_61 = (w61_dir / "rounds.tsv").read_bytes().splitlines(True)
    for fn_61, cap_61 in (("rounds.tsv", 5), ("timing.tsv", 2), ("commands.tsv", 21), ("cities.tsv", 2)):
        ls_61 = (w61_dir / fn_61).read_bytes().splitlines(True)
        (w61_dir / fn_61).write_bytes(b"".join(ls_61[:cap_61]))
    m_w61_h = experience_metrics(w61_dir, seat=0)
    assert m_w61_h["swing_volatility"] is None, m_w61_h
    (w61_dir / "rounds.tsv").write_bytes(b"".join(r_lines_61))
    (w61_dir / "theater-metrics.tsv").write_bytes((w61_dir / "theater-metrics.tsv").read_bytes().splitlines(True)[0])
    m_w61_d8 = experience_metrics(w61_dir, seat=0)
    assert m_w61_d8["diplomatic_consequence_rate"] is None and m_w61_d8["veteran_regiment_lineages"] is None, m_w61_d8
    (w61_dir / "rounds.tsv").unlink()
    (w61_dir / "initial.ew4save").write_bytes(b"EW4CPPS\x00" + b"\x00" * 1016)
    m_w61_ci = experience_metrics(w61_dir, seat=0)
    assert m_w61_ci["late_choke_ratio"] is None and m_w61_ci["decisive_breakthrough_rate"] is None, m_w61_ci
    # Wave 62: step-tape / auxiliary-round duration closure & R7 hegemony witness (W61-1, W61-2, W61-5)
    w62_dir = _make_synthetic_case(root / "w62_shortened", seat=0, seed=1805, n_rounds=6, with_narrative=False)
    (w62_dir / "final.ew4save").unlink(missing_ok=True)
    (w62_dir / "steps.txt").write_text("2000\n", encoding="utf-8")
    (w62_dir / "country-turns.tsv").write_text(
        "round\tcountry\tfirst_step\tnext_step\telapsed_us\n1\t0\t0\t50\t10\n1\t1\t50\t100\t10\n2\t0\t100\t150\t10\n2\t1\t150\t200\t10\n",
        encoding="utf-8",
    )
    for fn_62, cap_62 in (("rounds.tsv", 7), ("timing.tsv", 3), ("commands.tsv", 21), ("cities.tsv", 2), ("theater-metrics.tsv", 7)):
        ls_62 = (w62_dir / fn_62).read_bytes().splitlines(True)
        (w62_dir / fn_62).write_bytes(b"".join(ls_62[:cap_62]))
    (w62_dir / "experiment.tsv").write_bytes((w62_dir / "experiment.tsv").read_bytes().splitlines(True)[0])
    m_w62 = experience_metrics(w62_dir, seat=0)
    assert m_w62["swing_volatility"] is None and m_w62["played_rounds"] is None and m_w62["human_apt_p95"] is None, m_w62
    print(
        f"[PASS] Dim 6 Blunder Recovery: recoverable R_rec={br_good['recovery_elasticity']} vs "
        f"unrecoverable snowball R_rec={br_snowball['recovery_elasticity']} | common_round={br_offset['recovery_elasticity']:.6f}"
    )


    # A sparse timing prefix and a terminal step count cannot identify played duration.
    w63_sp = root / "w63_sparse_timing"
    w63_sp.mkdir(parents=True, exist_ok=True)
    (w63_sp / "experiment.tsv").write_text("scenario\tseat\tseed\tobservation_rounds\tcontent\nworld1805-theater.btl\t0\t1805\t120\t" + ("a" * 64) + "\n", encoding="utf-8")
    (w63_sp / "timing.tsv").write_text("round\tplanning_ticks\tplanning_p95_us\tsettlements\tsettle_p95_us\telapsed_ms\n" + "1\t100\t10\t50\t10\t5\n2\t120\t10\t60\t10\t5\n", encoding="utf-8")
    (w63_sp / "steps.txt").write_text("380\n", encoding="utf-8")
    (w63_sp / "rounds.tsv").write_text("round\tseat\tdefeated\tunits\tstrength\tkills\tunits_created\tunits_removed\ttiles\tcities\tports\tflags\tgold\tindustry\tfood\tmission\tsector\ttarget\n1\t0\t0\t10\t100\t0\t0\t0\t5\t2\t0\t0\t100\t50\t50\t0\t0\t0\n", encoding="utf-8")
    m_w63_sp = experience_metrics(w63_sp, seat=0)
    assert m_w63_sp["played_rounds"] is None and m_w63_sp["committed_timing_round"] == 2 and m_w63_sp["swing_volatility"] is None, m_w63_sp

    timing = w63_sp / "timing.tsv"
    whole = timing.read_bytes()
    timing.write_bytes(b"".join(whole.splitlines(True)[:-1]))
    shorter = experience_metrics(w63_sp, seat=0)
    assert shorter["played_rounds"] is None and shorter["committed_timing_round"] == 1
    timing.write_bytes(whole)
    assert experience_metrics(w63_sp, seat=0) == m_w63_sp


def run_self_test() -> int:
    print("=== Running tools/world_endgame.py --self-test (All 9 Gameplay Dimensions) ===")

    with tempfile.TemporaryDirectory(prefix="ew4_9dim_test_") as tmp:
        root = Path(tmp)
        br_good, br_snowball, br_offset = run_selftest_part_a(root)
        run_selftest_part_b(root, br_good, br_snowball, br_offset)

    # 5. Real R7 Verification (Prussia R121 stalemate + 10-seed replayability!)
    if DEFAULT_R7_PRUSSIA_STALEMATE.is_dir():
        m_pru = experience_metrics(DEFAULT_R7_PRUSSIA_STALEMATE, seat=6)
        assert m_pru["played_rounds"] == 120
        assert m_pru["longest_rounds_without_city_loss"] >= 50, m_pru["longest_rounds_without_city_loss"]
        assert m_pru["late_choke_ratio"] is not None and m_pru["late_choke_ratio"] < 0.20, m_pru["late_choke_ratio"]
        assert m_pru["tactical_schema"] == "legacy"
        print(
            f"[PASS] Real R7 Prussia R121 Stalemate: longest_no_loss={m_pru['longest_rounds_without_city_loss']}, "
            f"late_choke={m_pru['late_choke_ratio']}, early/mid/late={m_pru['early_mid_late_transfer_rates']}, "
            f"breakthrough={m_pru['decisive_breakthrough_rate']}, all_idle={m_pru['all_belligerent_idle_ratio']}"
        )
    else:
        print(f"[SKIP] Prussia R121 dir not found: {DEFAULT_R7_PRUSSIA_STALEMATE}")

    if DEFAULT_V2_PRUSSIA_LONGGAME.is_dir():
        m_v2 = experience_metrics(DEFAULT_V2_PRUSSIA_LONGGAME, seat=6)
        assert m_v2["tactical_schema"] == "legacy"
        print(
            f"[PASS] Real v2 Prussia Longgame (R{m_v2['played_rounds']}): idle_ratio={m_v2['idle_non_prep_ratio']}, "
            f"late_choke={m_v2['late_choke_ratio']}, breakthrough={m_v2['decisive_breakthrough_rate']}, "
            f"drama={m_v2['ludii_drama']}, surge_r={m_v2['surge_territorial_coupling']}"
        )

    seed_dirs = [DEFAULT_R7_SEEDS_ROOT / f"seed_{s}" for s in range(1805, 1815)]
    if all(d.is_dir() for d in seed_dirs):
        rep = compute_replayability_metrics(seed_dirs, seat=0)
        assert rep["n_seeds"] == 10
        assert 0.0 < rep["focal_captured_city_jaccard_distance"] <= 1.0
        assert 0.0 < rep["global_city_milestone_levenshtein"] <= 1.0
        assert rep["doctrine_entropy_retention_ratio"] is not None and rep["doctrine_entropy_retention_ratio"] > 0.80
        print(
            f"[PASS] Real R7 10-Seed Replayability (1805..1814): "
            f"J_focal_city={rep['focal_captured_city_jaccard_distance']}, "
            f"J_global_city={rep['global_captured_city_jaccard_distance']}, "
            f"JSD_open={rep['opening_axis_jsd']}, Lev_global={rep['global_city_milestone_levenshtein']}, "
            f"doc_retention={rep['doctrine_entropy_retention_ratio']}"
        )
    else:
        print(f"[SKIP] R7 10-seed dir not found: {DEFAULT_R7_SEEDS_ROOT}")

    print("[PASS] ALL world_endgame.py --self-test checks PASSED!")
    return 0
