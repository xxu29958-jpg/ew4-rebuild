"""Collect four local continuations without changing the searched root."""
import sys,subprocess
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from sax183 import table,sha
root,origin,base=map(Path,sys.argv[1:4])
k,h,path=next(r for r in table(origin/"inputs.txt")if r[0]=="g0031-0-3655237059_23")
ref=next(r for r in table(base/"96/trace.tsv")if r[0]==k)
feed="\t".join([k,h,ref[4],ref[26],ref[27],path])+"\n"
folder=root/"analysis"
out=folder/"terms.tsv"
exe=root/"explain.exe"
if len(sys.argv)>4 and not folder.exists():
    folder.mkdir()
    with out.open("xb")as f,(folder/"front.tsv").open("xb")as log:
        subprocess.run([exe,sys.argv[4],folder],input=feed.encode(),stdout=log,stderr=f,timeout=90,check=True)
    with (folder/"stamp").open("x")as f:print(sha(exe),sha(out),file=f)
assert (folder/"stamp").read_text().split()==[sha(exe),sha(out)]
assert sha(folder/"tick3.ew4save")==ref[27]
q={r[2]:[r[6],r[8],r[10],r[11]] for r in table(root/"5073/conditional.tsv")}
assert {r[1]:r[2:]for r in table(out) if r[0]=="Q"}=={k:q[k]for k in ("5073","5508","5507","5075")}
