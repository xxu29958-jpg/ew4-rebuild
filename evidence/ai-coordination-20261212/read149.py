"""Independently bind first-layer observations to archived searches."""
from pathlib import Path
import hashlib
import csv
from collections import namedtuple, Counter, defaultdict
import json
import subprocess
import sys

if not __debug__:
    raise RuntimeError("keep assertions enabled")
fields = """id score sector mission target committed reviewed reserves money industry funds ind owner seen actor hostile
complete ordinary strength allied enemy attack prior_target prior_risk prior_city prior_force prior_allies prior_foe
own_after foe_after dest value fog city danger capture momentum captured keep held other secondary clipped limited""".split()
Realized = namedtuple("Realized", ["key","country","round","winner"] + fields)


def rows(file):
    with file.open(encoding="utf-8") as f:
        yield from csv.reader(f, delimiter="\t")


def digest(file):
    return hashlib.sha256(file.read_bytes()).hexdigest()


def read(q,b):
    path = q / "values.tsv"
    cases = {r[0]:r for r in rows(b / "96/trace.tsv") if r[0]!="key" and int(r[14])}
    index, signals, ids = {},{},[]
    for t,*r in rows(b / "96/detail.tsv"):
        if t=="I":
            k=r[0]
            prefix=r[5]
        if k in cases:
            if t=="T":signals[k]=(r[0],prefix)
            if t=="R" and r[2]=="1":index[k,r[0]]=r[9]
    got, result = {}, []
    current = None
    for event,k,*v in rows(path):
        if event=="T":
            assert current is None and k in cases
            current=k
            info=cases[k]
            assert v[:2]==[info[6],info[5]] and v[3]==info[13] and (v[2],v[4])==signals[k]
            ids.append(k)
        elif event=="F":
            assert k==current and v==["1"]
            current=None
        else:
            assert k==current and event=="S"
            key=(k,v[0])
            assert index[key]==v[1]
            got[key]=v[1]
            values=[float(x) if field in ("capture","momentum","keep","limited") else int(x)
                    for field,x in zip(fields,v,strict=True)]
            result.append(Realized(k,int(info[6]),int(info[5]),int(info[19]),*values))
    assert got==index and ids==list(cases) and current is None
    return result


def run(q,b,assets):
    refs={r[0]:r for r in rows(b / "96/trace.tsv") if r[0]!="key" and int(r[14])}
    entries=[[k,h,refs[k][4],p] for k,h,p in rows(b / "inputs.txt") if k in refs]
    raw="".join("\t".join(row)+"\n" for row in entries).encode()
    out=q/"values.tsv"
    with out.open("xb")as f:
        subprocess.run([q/"probe.exe",assets],stdout=f,input=raw,timeout=600,check=True)
    vals=read(q,b)
    print(len(entries),len(vals),digest(out),flush=True)


if __name__=="__main__":
    run(*map(Path,sys.argv[1:]))
