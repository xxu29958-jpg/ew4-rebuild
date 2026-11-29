"""Branch the live duel into fresh processes at six natural v28 boundaries."""
import csv
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def rows(path):
    with path.open(encoding="utf-8", newline="") as stream:
        return list(csv.DictReader(stream, delimiter="\t"))


def raw_suffix(path, after):
    lines = path.read_bytes().splitlines(keepends=True)
    return lines[0] + b"".join(row for row in lines[1:] if int(row.split(b"\t", 1)[0]) > after)


def main():
    exe, assets, experiment, build = map(Path, sys.argv[1:])
    root = Path(tempfile.mkdtemp(prefix="v28-cold-", dir=build))
    horizon = 180
    command = [str(exe), "stage0b-replay", str(assets), str(experiment)]
    base = root / "uninterrupted"

    def run(output, *args):
        subprocess.run([*command, str(output), "--stop-after", str(horizon), *args], check=True)

    run(base, "--checkpoints", "--cutoff", str(horizon))
    original = (base / "final.ew4save").read_bytes()
    assert int.from_bytes(original[8:12], "little") == 28
    assert original == (base / "cutoff/game.ew4save").read_bytes()
    command_path = base / "commands.tsv"
    commands = command_path.read_bytes().splitlines(keepends=True)
    rng = rows(base / "rng.tsv")
    assert len(rng) == horizon + 1 and int(rng[-1]["step"]) == horizon
    evidence = {}
    for boundary in ("planning", "submitted", "move_attack", "followup", "turn", "advisor"):
        checkpoint = base / boundary
        side = (checkpoint / "duel.tsv").read_text().splitlines()
        step = int(side[0].split()[1])
        assert 0 < step < horizon
        if boundary == "advisor":
            assert int(side[-1].split()[0]) > 0
        if boundary == "turn":
            assert int(side[-1].split()[0]) == 0
        branch = root / boundary
        run(branch, "--resume-from", str(checkpoint), "--cutoff", str(horizon))
        assert (branch / "initial.ew4save").read_bytes() == (checkpoint / "game.ew4save").read_bytes()
        assert (branch / "final.ew4save").read_bytes() == original, boundary
        assert (branch / "cutoff/duel.tsv").read_bytes() == (base / "cutoff/duel.tsv").read_bytes()
        tail = (branch / "commands.tsv").read_bytes()
        assert tail == raw_suffix(command_path, step), boundary
        prefix = [line for line in commands[1:] if int(line.split(b"\t", 1)[0]) <= step]
        joined = commands[0] + b"".join(prefix) + tail[len(commands[0]):]
        assert joined == command_path.read_bytes()
        assert rows(branch / "rng.tsv") == rng[step:], boundary
        evidence[boundary] = {"step": step, "round": int(side[0].split()[2]), "seat": int(side[0].split()[3]),
                              "ignored": int(side[-1].split()[0]), "sha256_checkpoint": hashlib.sha256(
                                  (checkpoint / "game.ew4save").read_bytes()).hexdigest(),
                              "resumed_commands": len(tail.splitlines()) - 1}
    wrong_seed = root / "different-experiment"
    wrong_seed.mkdir()
    meta = (experiment / "experiment.tsv").read_text().splitlines()
    identity = meta[1].split("\t")
    identity[2] = str(int(identity[2]) + 1)
    (wrong_seed / "experiment.tsv").write_text(meta[0] + "\n" + "\t".join(identity) + "\n")
    mismatch = subprocess.run([str(exe), "stage0b-replay", str(assets), str(wrong_seed), str(root / "rejected"),
                               "--resume-from", str(base / "advisor")], capture_output=True, text=True)
    assert mismatch.returncode and "Duel experiment differs" in mismatch.stderr and not (root / "rejected").exists()
    summary = {"mismatched_experiment_rejected": True, "version": 28, "horizon": horizon, "fresh_process_branches": evidence,
               "commands": len(commands)-1, "rng_after_every_tick": True,
               "sha256_terminal": hashlib.sha256(original).hexdigest(),
               "sha256_commands": hashlib.sha256(command_path.read_bytes()).hexdigest()}
    (root / "verification.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    print(root / "verification.json")


if __name__ == "__main__":
    main()
