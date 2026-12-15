"""Read the portable driver's results against exact Python integer operations."""
from itertools import product
import hashlib
from pathlib import Path
import random
import subprocess
import sys

low, high = -(2**31), 2**31-1


def clamp(value):
    return min(high, max(low, value))


def term(value, weight):
    # Round the binary64 product by its exact integer ratio, away from zero on ties.
    num, denom = (value * weight).as_integer_ratio()
    absolute = (2*abs(num)+denom)//(2*denom)
    return -absolute if num < 0 else absolute


def evaluate(a,b,c,d,e,f,w,z):
    loss = max(0,a-b)
    gain = max(0,c-b)
    adjusted = min(a,b) - max(0,b-c)//2
    extra = term(d,w)+term(e,z)
    return (loss, min(loss,gain), gain, clamp(adjusted), extra+a, extra+f, clamp(extra+a), clamp(extra+f))


def cases():
    limits = [low, low+1, -1, 0, 1, high-1, high]
    for a,b,c,d,e in product(limits, repeat=5):
        yield a,b,c,d,e,-1-a,1.,.5
    rng = random.Random(212)
    for i in range(16384):
        w,z = [(0.85,0.45),(-1.,1.),(.5,.25),(1.,1.)][i%4]
        yield (*(rng.randint(low, high) for _ in range(6)),w,z)


def main(executable):
    sample = list(cases())
    raw = "".join(" ".join(map(str,s))+"\n" for s in sample).encode("ascii")
    proc = subprocess.run([Path(executable).resolve()], input=raw, capture_output=True, timeout=60, check=True)
    rows = proc.stdout.splitlines()
    if len(rows) != len(sample):
        raise ValueError("Wrong output length")
    saved = penalized = published = 0
    for values, row in zip(sample, rows):
        expected = evaluate(*values)
        if tuple(map(int,row.split())) != expected:
            raise ValueError((values,expected,row))
        a,b,c,d,e,f,w,z = values
        delta = term(d, w)+term(e, z)
        saved += int(clamp(delta) != delta and clamp(delta+a)==delta+a)
        penalized += int(clamp(c-b) != c-b and expected[3] != low)
        published += int(clamp(expected[4])!=expected[4])
    print("cases, delta restored, wide difference with nonminimum result, clipped finals",
          len(rows), saved, penalized, published)
    print("result sha256", hashlib.sha256(b"\n".join(rows)+b"\n").hexdigest())


if __name__ == "__main__":
    main(sys.argv[1])
