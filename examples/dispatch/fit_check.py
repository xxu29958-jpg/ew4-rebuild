"""Regression tests on the independent Relay adapter and its exported predictor."""
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from fit import prepare, results, require, calibration, TASK  # noqa: E402


def refused(fn):
    try:
        fn()
    except ValueError:
        return
    raise ValueError("invalid experiment accepted")


def verify(sample, predictor, model):
    archived = (HERE / "events.tsv").read_bytes().replace(b"\r\n", b"\n")
    data = subprocess.run([sample, HERE / "networks.txt", "32"], check=True, capture_output=True).stdout
    data = data.replace(b"\r\n", b"\n")
    require(data == archived, "receipt replay differs")
    parts = prepare(data)
    tr, va = parts["train"], parts["tune"]
    refused(lambda: calibration.fit(TASK, tr, va + tr[:1]))
    refused(lambda: calibration.holdout(TASK, tr, va, parts["held"] + va[:1]))
    refused(lambda: prepare(data.replace(b"slack\tminutes", b"minutes\tslack", 1)))
    refused(lambda: prepare(data + data.splitlines(keepends=True)[1]))
    refused(lambda: prepare(data[:-30]))
    header, report = results(data, predictor)
    require(header == model.read_text(encoding="utf8"), "unexpected deployed header")

    # Change receipts only on the unseen network. Preserve legal bounds and
    # label consistency. The fit must be identical while unseen scores move.
    altered = []
    for line in data.splitlines():
        if line.startswith(b"delta\t"):
            fields = line.split(b"\t")
            delay = 3 - int(fields[-3])
            on_time = int(fields[6]) >= delay
            fields[-4:-1] = [b"1" if on_time else b"0", str(delay).encode(), b"0" if on_time else b"1"]
            line = b"\t".join(fields)
        altered.append(line + b"\n")
    alt, report2 = results(b"".join(altered))
    require(alt == header and report2["metrics"]["unseen"] != report["metrics"]["unseen"]
            and report2["metrics"]["held"] == report["metrics"]["held"], "held-out data leak")
    for row in (b"0 4 3\n", b"1 1 1 1 1 1 1\n", b"0 1 2 3 0 nan\n"):
        p = subprocess.run([predictor], input=row, capture_output=True)
        require(p.returncode != 0, "invalid prediction accepted")
    print(report["events_sha256"], report["header_sha256"], report["parity"])


if __name__ == "__main__":
    verify(Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3]))
