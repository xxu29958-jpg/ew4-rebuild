"""Time original saves inside the normal entry, check event and settlement hashes as well."""
import sys
from pathlib import Path
here,prior,mats=map(Path,sys.argv[1:4])
sys.path.insert(0,str(here))
sys.argv=sys.argv[:1]+sys.argv[4:]
from paths178 import out, assets, diff, changed, active, arm, controls, sha
import subprocess
from start145 import table
from statistics import median

narrow={k for k in diff-changed if active[k].stats['tree']}
panel=diff-changed-narrow
cases=sorted(changed|set(sorted(narrow)[:5])|set(sorted(panel)[:8])|set(sorted(controls)[:4]))
keys={k:[k,h,p]for k,h,p in table(mats/'inputs.txt')}
assert all(sha(Path(keys[k][2]))==keys[k][1]for k in cases)
off=table(prior/"off.tsv")[1:]
assert all(keys[row[0]][1]==row[1]==sha(Path(keys[row[0]][2]))for row in off)
def timed(label,tag,refs):
    work=out/"time"
    exe=out/(label+".exe")
    path,log,stamp=[work/(tag+"."+e) for e in ("tsv","log","id")]
    ordered=[t[0]for t in refs]
    if not path.exists() and assets:
        work.mkdir(exist_ok=True)
        raw="".join("\t".join(keys[k])+"\n"for k in ordered).encode()
        with path.open("xb")as f,log.open("xb")as err:
            subprocess.run([exe,assets],input=raw,stdout=f,stderr=err,check=True,timeout=240)
        with stamp.open("x")as f:
            print(sha(exe),sha(path),sha(log),file=f)
    assert stamp.read_text().split()==[sha(exe),sha(path),sha(log)]
    peak=int(table(log)[-1][1])
    rows=table(path)[1:]
    for g,r in zip(rows,refs,strict=True):
        if label=="off":
            # The older no-probes fixture deliberately omitted the six
            # optional belief observations. They have no historic comparator.
            import hashlib
            empty=hashlib.sha256(b"").hexdigest()
            assert r[7:13]==["0"]*4+[empty,empty]
            assert g[:7]==r[:7] and g[13:28]==r[13:28]
        else:
            assert g[:-1]==r[:28],(g[0],[i for i,(x,y)in enumerate(zip(g[:-1],r))if x!=y])
    return [int(a[-1])for a in rows],peak

timed("off","off",off)
if __name__=="__main__":print("closed",len(off),sum(int(r[14])for r in off))
times=[[],[]]
for i,v in enumerate((0,1,1,0,1,0,0,1)):
    data=[active,arm][v]
    d,m=timed('measure'+str(v),str(i),[data[k].brief for k in cases])
    times[v].append((d,m))
    if __name__=="__main__":print(v,len(d),round(sum(d)/1e6,2),round(m/2**20,2),flush=True)
for batch in times:
    ms=[x/1e6 for row,peak in batch for x in row]
    if __name__=="__main__":print(len(ms),median(ms),sorted(ms)[(95*len(ms)-1)//100],max(m for d,m in batch))
