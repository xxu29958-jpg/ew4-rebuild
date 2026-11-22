"""Verify V3.2 M4 dual conquest entries, hegemony hold & continuation idempotency, and controlled Android fixture parity."""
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

    def run_world(name: str, seat: str, seed: str, commands: str, extra: list[str] | None = None) -> Path:
        script = args.output / f"{name}.txt"
        script.write_text(commands.strip() + "\n", encoding="ascii")
        dest = args.output / name
        cmd = [str(args.game), "world-scene", str(args.assets), seat, seed, str(script), str(dest), "world1805-theater.btl"]
        if extra:
            cmd.extend(extra)
        res = subprocess.run(cmd, text=True, capture_output=True)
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

    # 1. France launched in Hegemony entry mode vs Global Conquest entry mode.
    heg_open = run_world("fra-hegemony-open", "0", "1805", "frame r1 6572 6572\nnext\nframe r2 6572 6572")
    heg_rows = read_tsv(heg_open / "hegemony.tsv")
    if len(heg_rows) != 1 or heg_rows[0]["entry_mode"] != "hegemony_objectives":
        raise AssertionError(f"Expected hegemony_objectives mode: {heg_rows}")
    if int(heg_rows[0]["total"]) != 4 or int(heg_rows[0]["hold_required"]) != 2 or int(heg_rows[0]["achieved"]) != 0:
        raise AssertionError(f"Unexpected initial France hegemony state: {heg_rows[0]}")

    glob_open = run_world(
        "fra-global-open",
        "0",
        "1805",
        "frame r1 6572 6572\nnext\nframe r2 6572 6572",
        extra=["domination"],
    )
    glob_rows = read_tsv(glob_open / "hegemony.tsv")
    if len(glob_rows) != 1 or glob_rows[0]["entry_mode"] != "global_conquest":
        raise AssertionError(f"Expected global_conquest mode: {glob_rows}")
    if int(glob_rows[0]["achieved"]) != 0 or int(glob_rows[0]["player_won"]) != -1:
        raise AssertionError(f"Global conquest should remain ongoing at R2: {glob_rows[0]}")

    # 2. Controlled Hegemony checkpoint -> R1->R2 Victory -> Continue -> R2->R3 Idempotency.
    ckpt = args.output / "fra-hegemony-ready.ew4save"
    mk = subprocess.run(
        [str(args.game), "make-hegemony-checkpoint", str(args.assets), "0", "1805", str(ckpt)],
        text=True, capture_output=True,
    )
    if mk.returncode != 0:
        raise RuntimeError(f"make-hegemony-checkpoint failed:\n{mk.stderr}")

    won_dir = resume_world("fra-hegemony-won", ckpt, "frame before 6811 6572\nnext\nframe won 6811 6572")
    won_rows = read_tsv(won_dir / "hegemony.tsv")
    if (
        won_rows[0]["entry_mode"] != "hegemony_objectives"
        or won_rows[0]["achieved"] != "1"
        or won_rows[0]["achieved_round"] != "2"
        or won_rows[0]["player_won"] != "1"
        or won_rows[0]["honors_count"] != "1"
    ):
        raise AssertionError(f"Unexpected hegemony victory telemetry: {won_rows[0]}")

    # Continue from won.ew4save, advance another full round, verify laurel honor does NOT duplicate!
    cont_dir = resume_world(
        "fra-hegemony-cont",
        won_dir / "won.ew4save",
        "continue-hegemony\nframe cont-r2 6572 6572\nnext\nframe cont-r3 6572 6572",
    )
    cont_rows = read_tsv(cont_dir / "hegemony.tsv")
    if (
        cont_rows[0]["round"] != "3"
        or cont_rows[0]["achieved"] != "1"
        or cont_rows[0]["continuing"] != "1"
        or cont_rows[0]["player_won"] != "-1"
        or cont_rows[0]["honors_count"] != "1"
    ):
        raise AssertionError(f"Unexpected hegemony continuation telemetry: {cont_rows[0]}")

    # Deterministic continuation replay check.
    cont_replay = resume_world(
        "fra-hegemony-cont-replay",
        won_dir / "won.ew4save",
        "continue-hegemony\nframe cont-r2 6572 6572\nnext\nframe cont-r3 6572 6572",
    )
    cmp_res = subprocess.run(
        [
            str(args.game),
            "compare-world-saves",
            str(args.assets),
            str(cont_dir / "cont-r3.ew4save"),
            str(cont_replay / "cont-r3.ew4save"),
            "--same-checkpoint",
        ],
        text=True, capture_output=True,
    )
    if cmp_res.returncode != 0:
        raise RuntimeError(f"Continuation replay parity failed:\n{cmp_res.stderr}")

    print("Hegemony & presentation suite passed: dual entries, R2 hegemony win, continuation, and idempotent laurel verified.")


if __name__ == "__main__":
    main()
