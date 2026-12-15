"""Check before/after decisions and paired heap counters without any private saves."""
import csv
import hashlib
from pathlib import Path
from statistics import median


def check(ok, msg):
    if not ok:
        raise ValueError(msg)


def read(part, digest):
    text = Path(__file__).with_name("material135-" + part + ".tsv").read_text(encoding="ascii")
    check(hashlib.sha256(text.encode()).hexdigest() == digest, part)
    return list(csv.DictReader(text.splitlines(), delimiter="\t"))


def main():
    obs = read("input", "ffd47e91f139356cabce41f968d51ab0fcee79e4d37f0aebd69048229bceffa0")
    sample = read("samples", "ef02c0155c291ef5186a167394253ca2d63aaa2bcd1b9ea0f455386fd5b3e17c")
    contexts = {r["case"]: r for r in obs}
    check(len(contexts) == len(obs) == 305, "decision coverage")
    check(all(r["prior"] == r["current"] and 0 <= int(r["nodes"]) <= 96 for r in obs), "decision parity")
    keys = ("nodes", "draws", "issued", "C_ok", "D_ok", "C_miss", "D_miss", "skipped_sectors")
    print(dict(zip(keys, [sum(int(r[k]) for r in obs) for k in keys])))
    index = {(r["case"], int(r["repetition"]), int(r["version"])): r for r in sample}
    cases = {k for k, _, _ in index}
    check(len(index) == len(sample) == 576 and len(cases) == 12, "sample coverage")
    for k in sorted(cases):
        ex = contexts[k]
        counts = set()
        times = [[], []]
        for i in range(24):
            a, b = pair = [index[k, i, variant] for variant in range(2)]
            check(a["A"] == b["A"] and a["B"] == b["B"], "independent reactions")
            for variant, r in enumerate(pair):
                check(int(r["order"]) == (variant + i) % 2, "alternate")
                check(r["nodes"] == ex["nodes"] and r["winner"] == ex["selected"], k)
                for f in "CD":
                    check(int(r[f]) == int(ex[f + "_ok"]) + (1 - variant) * int(ex[f + "_miss"]), (k, f))
                times[variant].append(int(r["ns"]) / 1e6)
            counts.add(tuple(int(a[f]) - int(b[f]) for f in ("calls", "bytes")))
        check(len(counts) == 1, "allocation change")
        calls, amount = counts.pop()
        check((calls > 0 and amount > 0) if int(ex["skipped_sectors"]) else calls == amount == 0, k)
        print(k, "fewer requests / bytes", calls, amount, "ms", *[round(median(t), 4) for t in times])


if __name__ == "__main__":
    main()
