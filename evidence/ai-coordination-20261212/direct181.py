"""Bind noninstrumented state, action and RNG hashes to both projection legs."""
from pathlib import Path
from statistics import median
import hashlib,json,subprocess,sys
here,q,prev,inputs=map(Path,sys.argv[1:5])
asset=Path(sys.argv[5]) if len(sys.argv)>5 else None
sys.path.insert(0,str(here))
from start145 import sha,table
data={k:(k,h,p)for k,h,p in table(inputs/'inputs.txt')}
def checked(folder,tag,name):
    paths=[folder/(tag+'.'+ext)for ext in ('tsv','log','id')]
    assert paths[2].read_text().split()==[sha(name),sha(paths[0]),sha(paths[1])]
    return table(paths[0])[1:],int(table(paths[1])[-1][1])

def measure(bin, expected, tag):
    work=q/'direct'
    if not (work/(tag+'.id')).exists() and asset:
        work.mkdir(exist_ok=True)
        feed=''.join('\t'.join(data[r[0]])+'\n'for r in expected).encode()
        paths=[work/(tag+'.'+ext)for ext in ('tsv','log','id')]
        with paths[0].open('xb')as out, paths[1].open('xb')as err:
            subprocess.run([bin,asset],input=feed,stdout=out,stderr=err,check=True,timeout=90)
        with paths[2].open('x') as out:print(sha(bin),sha(paths[0]),sha(paths[1]),file=out)
    records,peak=checked(work,tag,bin)
    for a,b in zip(records,expected,strict=True):
        assert a[:-1]==b[:28],(b[0],[j for j in range(28)if a[j]!=b[j]])
    return [int(x[-1])for x in records],peak

off=checked(prev/'time','off',prev/'off.exe')[0]
measure(q/'off.exe',off,'off')
refs=[{r[0]:r for r in table(root/'96/trace.tsv')[1:]}for root in (q,q/'rebound')]
assert refs[0].keys()==refs[1].keys()
all_cases=sorted(refs[0])
delta=[k for k in all_cases if refs[0][k][20]!=refs[1][k][20]]
original=set(json.loads((q/'selection.json').read_bytes()))
sample=delta+sorted(original-set(delta))[:10]+sorted(set(all_cases)-original)[:5]
assert len(sample)==len(set(sample))
for k in set(all_cases)|{x[0]for x in off}:assert sha(Path(data[k][2]))==data[k][1]
results={"off":[len(off),sum(int(r[14])for r in off)],"normal":len(all_cases)}
measure(q/'direct.exe',[refs[1][k]for k in all_cases],"post")
t=[[],[]]
for i,v in enumerate((0,1,1,0,1,0,0,1)):
    exe=[prev/'measure1.exe',q/'direct.exe'][v]
    t[v].append(measure(exe,[refs[v][k] for k in sample],str(i)))
results['ms']=[]
for batch in t:
    vals=sorted(ns/1e6 for a,_ in batch for ns in a)
    results['ms'].append([len(vals),round(median(vals),4),round(vals[(95*len(vals)-1)//100],4),max(p for _,p in batch)])
print(results)
if asset:
    with (q/'meter.json').open('x')as f:json.dump(results,f,indent=2)
