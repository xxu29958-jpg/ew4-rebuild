"""Compare both original priority schedules up to the same second quote."""
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from run195 import *

j=425
k=names[j]
x=current[k]
jobs_=[(k+"@"+str(i),x.brief[1],x.brief[4],x.summary[1],i,authorities[j,i],index[k])for i in duos[j]]
exe=dest/"quotes.exe"
obs=dest/"quoted.tsv"
done=dest/"quoted.ok"
if assets and not obs.exists():
    raw="".join("\t".join(map(str,r))+"\n"for r in jobs_)
    with obs.open("xb")as out:
        subprocess.run([exe,assets,dest],input=raw.encode(),stdout=out,check=True,timeout=60)
    with done.open("x")as f:print(sha(obs),sha(exe),file=f)
assert done.read_text().split()==[sha(obs),sha(exe)]
quotes=defaultdict(list)
parsed=defaultdict(dict)
for row in table(obs):
    tag,key,tick,*r=row
    i=int(key.split("@")[-1])
    turn=records[j,i][0]
    if tag in ("H","J"):
        assert turn[tag][0].digest==r[-1]
        parsed[i][tag]=r[-1]
    if tag=="Q"and tick=="3":
        quotes[i].append(list(map(int,r)))
    if tag=="P" and tick=="3":
        assert [int(r[19]),int(r[17]),int(r[18]),int(r[20])]==list(turn["A"][1][2:6])
        parsed[i][tag]=r
assert set(quotes)==set(parsed)=={0,4}and all(set(t)==set("HJP")for t in parsed.values())
review()
if __name__=="__main__":
    for i,t in quotes.items():
        print(i,len(t),sorted(t,key=lambda x:-x[6])[:4])
    with (dest/"public/quotes195.json").open("x",encoding="ascii")as f:
        print(json.dumps(quotes,separators=(",",":")),file=f)
