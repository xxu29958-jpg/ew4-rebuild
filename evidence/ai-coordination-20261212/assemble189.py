"""Recover only objective parameters and tie order from the prepared context. No world steps."""
import sys,json,subprocess
from pathlib import Path
from collections import Counter,defaultdict
if not __debug__:
    raise RuntimeError("enable assertions")
args=sys.argv
here=Path(args[1])
out=Path(args[18])
assets=Path(args[19])if len(args)>19 else None
sys.path[:0]=[str(here),str(Path(args[17])/'public')]
sys.argv=args[:18]
from exact185 import index,after,table,sha
sys.argv=args
def load(f):
    return json.loads((here/f).read_bytes())
pool=load('wide185.json')['inputs']
keys=[k for k,v in after.items()if v.meta[7]=='0'or k in pool]
assert len(keys)==166
program=out/'objectives.exe'
ledger=out/'parameters.tsv'
receipt=out/'parameters.ok'
if assets and not ledger.exists():
    inputs="".join("\t".join((k,after[k].brief[1],after[k].brief[4],str(index[k])))+"\n"for k in keys).encode()
    with ledger.open("xb")as f:
        subprocess.run([program,assets],input=inputs,stdout=f,check=True,timeout=180)
    with receipt.open("x")as f: print(sha(program),sha(ledger),file=f)
assert receipt.read_text().split()==[sha(program),sha(ledger)]
params=defaultdict(dict)
archive=load("admission185.json")
for k,info,i,j,w,c,sig in table(ledger):
    v=after[k]
    assert info==v.summary[1]and i not in params[k]
    row=v.candidates[int(i)]
    assert row[1]==i and row[3]=="1"and row[18]==sig
    params[k][i]=[int(j),float(w),int(row[13]),int(c),int(row[10])]
assert list(params)==keys
# Shared panels start on sample zero. UCB tie scores instead come
# from the observed screen. Use the actual archived UCB events.
screens={}
for row in table(Path(args[17])/"final.tsv"):
    if row[0]=="T":
        name=row[1]
        target=int(row[4])!=0
        order=[int(x.split(",")[0])for x in row[13:]]
    elif target and row[:2]==["E","0"]:
        slot=order[int(row[2])]
        value=int(row[8])
        assert screens.setdefault((name,slot),value)==value
assert len(screens)==len(pool)*13
records=[]
for a,(k,v)in enumerate(after.items()):
    if k not in params:continue
    m={int(i):vals for i,vals in params[k].items()}
    assert len(m)==sum(x[3]=="1"for x in v.candidates)
    assert archive["rows"][a][0]==v.brief[1][:16]
    assert sha(Path(index[k]))==v.brief[1]
    assert v.brief[1][:16]and sorted(t[0]for t in m.values())==list(range(len(m)))
    if k in pool:
        assert len(m)==13
        for i in m: m[i][4]=screens[k,i]
    entries=[list(map(int,e[2:7]+e[8:10])) for e in v.events if e[:2]==['E','2']]
    details=[list(map(int,e[1:])) for e in v.events if e[0]=='V']
    assert len(entries)==len(details)
    assert k in pool or bool(entries)
    offers=[[int(x[i])for i in (1,5,6,7,14)]for x in v.candidates if x[3]=='1']
    records.append(dict(id=a,group=pool.index(k) if k in pool else -1,params=m,
                        winner=int(v.brief[19]),entries=entries,paths=details,offers=offers))
if __name__=="__main__":
    print(len(keys),sum(len(y["params"])for y in records),sum(len(y["entries"])for y in records))
    with (out/'public'/'paths189.json').open('x',encoding='ascii',newline='\n')as f:
        print(json.dumps(records,separators=(',',':')),file=f)
