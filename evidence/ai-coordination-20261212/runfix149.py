"""Matched review of the affected situations, plus controls with and without old objectives."""
from pathlib import Path
import sys
import subprocess
import json
from collections import Counter
here = Path(__file__).resolve().parent
sys.path.insert(0, str(here))
from read149 import read, rows, digest
from start145 import run


def targets(values):
    return {r.key for r in values if r.mission == 0 and r.attack != r.target and
            (not r.seen or r.prior_risk or r.prior_target != r.attack)}


def compare(b,q,assets,controls):
    old = read(q/"draw",b)
    keys = targets(old) | controls
    src = [v for v in rows(b/"inputs.txt") if v[0] in keys]
    assert len(src)==len(keys)
    dest = q / "corrected"
    base = {r[0]:r for r in rows(b / "96/trace.tsv") if r[0] in keys}
    raw = "".join("\t".join([k,h,base[k][4],p])+"\n" for k,h,p in src)
    with (dest/"values.tsv").open("xb")as out:
        subprocess.run([dest/"inspect.exe",assets],input=raw.encode(),stdout=out,timeout=300,check=True)
    run(dest,assets,"96",dest/"compare.exe",96,0,src)


if __name__=="__main__":
    compare(*map(Path,sys.argv[1:4]),set(sys.argv[4:]))
