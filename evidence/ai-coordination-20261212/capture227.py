"""Capture paired V29 observations and their costs. Local assets are not part of the export.
Args: assets root, input root, private manifest, new output folder, baseline executable,
candidate executable. The input is a tab-separated table with five columns in this order:
sample, key, relative_path, sha256, enabled (1). Each input must have a different digest.
"""

import csv
import hashlib
from pathlib import Path
import subprocess
import sys


def digest(b):
    return hashlib.sha256(b).hexdigest()


def capture(assets, root, manifest, dest, plain, extended):
    groups = {k: [] for k in ("build", "check", "wait", "native", "roots")}
    seen = set()
    keys = set()
    with manifest.open("r", encoding="utf8", newline="") as f:
        for sample, k, name, expected, on in csv.reader(f, delimiter="\t"):
            if not k or k in ("skip", "peak") or any(v.isspace() for v in k + name) or on != "1":
                raise ValueError("manifest fields")
            path = (root / name).resolve(strict=True)
            if (
                not path.is_relative_to(root)
                or digest(path.read_bytes()) != expected
                or expected in seen
                or (sample, k) in keys
            ):
                raise ValueError("input evidence")
            keys.add((sample, k))
            seen.add(expected)
            groups[sample].append(f"{k} {name} {expected} 1\n")
    if not all(groups.values()):
        raise ValueError("missing sample")
    dest.mkdir(parents=True, exist_ok=True)
    for tag, data in groups.items():
        inputs = "".join(data).encode()
        for suffix, exe in (("a0", plain), ("a2", extended)):
            base = dest / (tag + suffix)
            tsv, log, stamp = [base.with_suffix(s) for s in (".tsv", ".log", ".ok")]

            def fingerprint():
                return " ".join([digest(inputs), *[digest(x.read_bytes()) for x in (exe, tsv, log)]])

            if stamp.is_file():
                if stamp.read_text("ascii") != fingerprint():
                    raise ValueError("invalid capture")
                continue
            if tsv.exists() or log.exists():
                raise FileExistsError("incomplete capture")
            proc = subprocess.run(
                [exe, assets, root], input=inputs, capture_output=True, check=True, timeout=350
            )
            with tsv.open("xb") as f:
                f.write(proc.stdout)
            with log.open("xb") as f:
                f.write(proc.stderr)
            with stamp.open("x", encoding="ascii") as f:
                f.write(fingerprint())


if __name__ == "__main__":
    capture(*(Path(item).resolve() for item in sys.argv[1:]))
