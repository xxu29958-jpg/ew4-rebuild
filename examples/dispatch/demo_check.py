"""Local viewer smoke tests, including a one-byte change to a receipt."""
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent


def invoke(folder, *args, ok=True):
    command = [sys.executable, "-B", "-I", "-S", HERE / "demo.py", folder, *args]
    p = subprocess.run(command, capture_output=True)
    if ok != (p.returncode == 0):
        raise ValueError(p.stderr[:1600] if ok else "accepted modified demo")


def check(exe):
    with tempfile.TemporaryDirectory() as tmp:
        for i, network in enumerate(("canal", "ridge", "hub", "delta")):
            folder = Path(tmp) / ("proof " + network)
            args = ("--exe", exe, "--network", network, "--seed", str(4401 + i),
                    "--first", str(i % 2), "--left", "archive", "--right", "cma")
            invoke(folder, *args)
            invoke(folder, "--check")
            invoke(folder, *args, ok=False)
            path = folder / "receipts.tsv"
            path.write_bytes(path.read_bytes()[:-1] + b" ")
            invoke(folder, "--check", ok=False)
    print("four networks, two roles, four changed receipts and occupied directories rejected")


if __name__ == "__main__":
    check(Path(sys.argv[1]))
