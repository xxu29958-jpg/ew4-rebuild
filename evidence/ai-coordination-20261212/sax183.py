"""Collect the one missing tactical record and compare to the existing country window."""
import csv
import hashlib
from pathlib import Path
import subprocess
import sys

def table(p):
    with p.open(encoding="utf8") as f:
        yield from csv.reader(f,delimiter="\t")

def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def observe(root, origin, prior, base, assets=None):
    key="g0031-0-3655237059_23"
    k,h,path=next(r for r in table(origin/"inputs.txt") if r[0]==key)
    assert h==sha(Path(path))=="03f55e3ecde4ccc146857acfa44fadeab9aca54a821d8fe35e33d47a0582d9d9"
    ref=next(r for r in table(base/"96/trace.tsv") if r[0]==k)
    assert ref[1]==h
    folder=root/"direct"
    full=folder/"actions.tsv"
    trace=folder/"scores.tsv"
    exe=root/"sax.exe"
    if assets and not folder.exists():
        folder.mkdir()
        feed="\t".join([k,h,ref[4],ref[26],ref[27],path])+"\n"
        with full.open("xb")as f,trace.open("xb")as log:
            subprocess.run([exe,assets,folder],input=feed.encode(),stdout=f,stderr=log,timeout=90,check=True)
        with (folder/"stamp").open("x")as f:print(sha(exe),sha(full),sha(trace),file=f)
    assert (folder/"stamp").read_text().split()==[sha(exe),sha(full),sha(trace)]
    old=[r for r in table(prior/"turns-3/countries.tsv")if r[1]==k]
    actual=list(table(full))
    print(len(old),len(actual),[(i,l[0],r[0]) for i,(l,r)in enumerate(zip(old,actual))if l!=r][:10])
    # 147 predates the national budget recovery. Only the national node count changed.
    review,= [i for i,row in enumerate(old) if row[0]=="N"]
    assert old[review][6]=="73" and actual[review][6]==ref[14]=="80"
    old[review][6]=ref[14]
    assert old==actual and old[-1][0]=="F"
    assert old[-1][-2]==sha(folder/(old[-1][-2]+".ew4save"))
    return actual,list(table(trace))

if __name__=="__main__":
    observe(*map(Path,sys.argv[1:]))
