"""Compare old/new probe exports. Optional MSVC x64 fingerprint also rejects identical stale data."""
import argparse
import hashlib
from pathlib import Path


def require(ok, message):
    if not ok:
        raise ValueError(message)


def compare(mode, left, right, expected, check):
    import itertools
    digest = hashlib.sha256()
    rows = 0
    edges = 0
    counts = {b"C": 0, b"P": 0, b"A": 0}
    with left.open("rb") as a, right.open("rb") as b:
        for i, (x, y) in enumerate(itertools.zip_longest(a, b)):
            require(x and y and x.rstrip(b"\r\n") == y.rstrip(b"\r\n"), f"{mode} difference at {i}")
            row = x.rstrip(b"\r\n")
            if i:
                digest.update(b"\n")
            digest.update(row)
            if mode == "forecast":
                cells = row.split(b"\t")
                require(len(cells) == 9, f"columns at {i}")
                if i:
                    require(len(cells[-1].split(b",")) == 39, f"incomplete forecast at {i}")
                    if cells[5] == b"1":
                        require(float(cells[6]) < .04 and float(cells[7]) == .04, f"bad floor at {i}")
                        edges += 1
            else:
                block, idx, *values = row.split()
                require(block in counts and int(idx) == counts[block], f"unexpected order at {i}")
                counts[block] += 1
                if block == b"C":
                    require(len(values) == 3 + int(idx) % 8, f"genes at {i}")
                elif block == b"P":
                    require(len(values) == max(0, 1 + 8 * (int(idx) % 11 - 1)), f"track at {i}")
                else:
                    require(len(values) == 19, f"arc at {i}")
            rows += 1
    if mode == "forecast":
        require(rows == 129025 and edges == 332, "forecast coverage")
    else:
        require(counts == {b"C": 8192, b"P": 4096, b"A": 4096}, "operator coverage")
    print(mode, rows, digest.hexdigest())
    if check:
        require(digest.hexdigest() == expected, f"different {mode} build or data")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--forecast", type=Path, nargs=2, required=True)
    parser.add_argument("--operators", type=Path, nargs=2, required=True)
    parser.add_argument("--msvc-reference", action="store_true")
    args = parser.parse_args()
    compare("forecast", *args.forecast, "5e0fe1c2df77e412be21b0de43c3e37456f9fcff785e93bc4e51a75ea468ac34",
            args.msvc_reference)
    compare("operators", *args.operators, "ab87ea006bfad0174a2ea2eecf1de9dbc16e69828552fadde16fc3e3452fe57f",
            args.msvc_reference)
