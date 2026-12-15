"""Pay separately for queries missing from the archive. Do not supply them to gameplay."""
from pathlib import Path
import sys,subprocess,json
from collections import defaultdict,Counter
args=sys.argv
sys.path.insert(0,str(Path(__file__).resolve().parent))
from tails189 import Archive,answer,question
sys.argv=args[:19]
from assemble189 import sha,here,after,table,index,out
sys.argv=args
assets=Path(args[19])if len(args)>19 else None

archive=Archive(here,out/"public")
names=list(after)
jobs=[]
selected={}
for j,q in enumerate(archive.pending):
    masked,k,i,draws=q
    key=archive.names[k]if masked else names[k]
    v=after[key]
    jobs.append([key,j,v.summary[1],i,v.candidates[i][18],len(draws),*draws])
    selected[key]=[key,v.brief[1],v.brief[4],index[key]]
def encoded(rows):
    return ''.join('\t'.join(map(str,r))+'\n'for r in rows).encode()
spec=out/'tasks.tsv'
dest=out/'visits.tsv'
exe=out/'driver.exe'
proof=out/'visits.ok'
if assets and not dest.exists():
    with spec.open("xb")as f:
        f.write(encoded(jobs))
    with dest.open("xb")as f:
        subprocess.run([exe,assets,spec],input=encoded(selected.values()),stdout=f,check=True,timeout=240)
    with proof.open("x")as f:
        print(sha(exe),sha(spec),sha(dest),file=f)
assert proof.read_text().split()==[sha(exe),sha(spec),sha(dest)] and spec.read_bytes()==encoded(jobs)
assert all(sha(Path(path))==src for k,src,id,path in selected.values())
paths=defaultdict(list)
costs={}
for t,j,*fields in table(dest):
    j=int(j)
    values=list(map(int,fields))
    if t=="S":
        assert j not in costs
        costs[j]=values
    else:
        assert t=="V"
        paths[j].append(values)
assert set(paths)==set(costs)==set(range(len(jobs)))
if __name__=="__main__":
    print("fees",len(jobs),sum(v[2]for v in costs.values()),max(v[2]for v in costs.values()))
    print(Counter((len(q[3])==len(paths[j]),costs[j][2]==96)for j,q in enumerate(archive.pending)))
    with (out/'public'/'queries189.json').open("x",encoding="ascii",newline="\n")as f:
        print(json.dumps([[costs[j],paths[j]]for j in range(len(jobs))],separators=(',',':')),file=f)
