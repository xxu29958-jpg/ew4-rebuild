"""A public ledger of the comparisons. Requires original observations, never starts an AI run."""
import json,sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from arms183 import collect,sha,table

if not __debug__:
    raise SystemExit("need assertions")
root,origin,prior,base,old=map(Path,sys.argv[1:])
trace,local,homes,windows=collect(root,origin,prior,base)
starts=[i for i,x in enumerate(trace)if x[0]=='K']+[len(trace)]
assert len(starts)==4
phases=[]
for a,b in zip(starts,starts[1:]):
    t=trace[a:b]
    phase={'root':t[0][1:]}
    for mark in ['A','L','U']:
        phase[mark]=[r[1:] for r in t if r[0]==mark]
    for label in ('S','D','G','F','B'):
        values=[]
        for i,r in enumerate(t):
            if r[0]!=label:continue
            seq=t[i+1:i+4]
            assert [o[0] for o in seq]==['O']*3
            values.append([r[1:], [o[2:] for o in seq]])
        phase[label]=values
    phase["parts"]=[r[1:] for r in t if r[0]=="R"]
    phases.append(phase)
h={}; w={}
for name,home in homes.items():
    h[str(name)]=[[r[0],*r[2:]]for r in home if r[0]in ("P","A","B","N","D","R","F")]
    w[str(name)]=[[r[0],*r[3:]]for r in windows[name]if r[0]in ("N","A","Z","F","E","B")]
src=old/"initial.ew4save"
assert sha(src)=="03fd19eea684a6ff3155268dedf79afdb8bcb711339481797853e8f24a04fbdb"
history={}
for kind,idx,ids in (("commands",0,{144,148,150,159,423,425,427,429,431,433,1015,1698}),
                     ("exchanges",0,{150,429,433,710,716,1344,1348,1352,1356}),
                     ("cities",5,{1015,4768})):
    records=[]
    for r in table(old/(kind+".tsv")):
        if not r[idx].isdigit():continue
        if int(r[idx]) in ids:records.append(r[:7]if kind=="commands"else r)
        if kind!="cities"and int(r[idx])>max(ids):break
    assert {int(r[idx])for r in records}==ids
    history[kind]=records
out=dict(
    input="03f55e3ecde4ccc146857acfa44fadeab9aca54a821d8fe35e33d47a0582d9d9",
    start=sha(src),tactic=sha(root/"analysis/tick3.ew4save"),phases=phases,local=local,
    attack=list(table(root/"analysis/terms.tsv")),idle=list(table(root/"analysis/pass.tsv")),
    home=h,windows=w,old=history)
path=root/"public"/"sax183.json"
if path.exists():
    assert json.loads(path.read_bytes())==out
else:
    with path.open("x",encoding="utf8",newline="\n")as f:
        json.dump(out,f,separators=(',',':'))
        f.write('\n')
print(sha(path))
