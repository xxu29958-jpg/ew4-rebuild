"""Exercise archive rejection paths without starting a game or retraining."""
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from verify_archive import HASHES, ROOT, Comparison, require, saved


def refused(fn):
    try:
        fn()
    except ValueError:
        return
    raise ValueError("accepted damaged archive or incompatible comparison")


def main():
    agg = Comparison(False)
    exact = Comparison(True)
    agg.check(0., 1e-12, "bounded")
    require(agg.maximum == 1e-12 and agg.changed == 1, "difference lost")
    refused(lambda: exact.check(0., 1e-16, "exact"))
    for left, right in ((1., 1. + 2e-12), (2, 2.), (1, True), (0., float("nan")),
                        ([], [1]), ({"policy": 2}, {"policy": 3}), ("0", "1"), ({"a": 1}, {"b": 1})):
        refused(lambda: agg.check(left, right, "test"))
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        for name in HASHES:
            raw = saved(ROOT / "evidence/ai-coordination-20261212", name)
            (folder / ("relay90-" + name)).write_bytes(raw[:-1] + b" ")
            refused(lambda: saved(folder, name))
    print("strict and bounded numeric checks, five input tamper cases rejected")


if __name__ == "__main__":
    main()
