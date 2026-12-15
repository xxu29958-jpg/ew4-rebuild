"""Recover the missing per-order actions and matched turn-end states, never a fresh game."""
import csv
import hashlib
import json
from pathlib import Path
import subprocess
import sys

if not __debug__:
    raise RuntimeError("assertions required")


def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


def records(p):
    with p.open(encoding="utf-8") as f:
        yield from csv.reader(f, delimiter="\t")


def source(control):
    index = {k: (h, path) for k, h, path in records(control / "inputs.txt")}
    refs = list(records(control / "96/trace.tsv"))
    assert len(index) == len(refs) - 1
    for r in refs[1:]:
        h, path = index[r[0]]
        assert h == r[1]
        if int(r[14]):
            yield [r[0], h, r[4], r[26], r[27], path]


def run(q, assets, control, exe, start=0, stop=None):
    rows = list(source(control))[start:stop]
    assert rows
    saves = q / "states"
    saves.mkdir(exist_ok=True)
    target = q / f"turns-{start}"
    target.mkdir()
    data = "".join("\t".join(r) + "\n" for r in rows).encode()
    output = target / "countries.tsv"
    log = target / "err.log"
    with output.open("xb") as out, log.open("xb") as err:
        result = subprocess.run([exe, assets, saves], input=data, stdout=out, stderr=err, timeout=1800)
    done = [(r[1], r[-2], r[-1]) for r in records(output) if r[0] == "F"]
    for (k, final, receipt), (key, source_hash, _, _, settled, p) in zip(done, rows):
        assert key == k and receipt == settled and sha(saves / (final + ".ew4save")) == final
        assert sha(Path(p)) == source_hash
    print("verified through", start + len(done), "of", start + len(rows))
    if result.returncode:
        raise RuntimeError(log.read_text(encoding="utf-8", errors="replace")[-350:])
    assert len(done) == len(rows)
    with (target / "identity.json").open("x") as f:
        json.dump(dict(start=start, count=len(done), sha256=sha(output), binary=sha(exe),
                       baseline=sha(control / "96/trace.tsv")), f, indent=2)


if __name__ == "__main__":
    run(*map(Path, sys.argv[1:5]), *map(int, sys.argv[5:]))
