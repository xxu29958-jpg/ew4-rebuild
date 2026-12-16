"""Recheck the local pairs. The independent review table excludes private inputs."""
from pathlib import Path
import json
import sys
from hashlib import sha256

if not __debug__:
    raise RuntimeError("assertions required")
x=Path(sys.argv[1])
def sha(f):
    return sha256(f.read_bytes()).hexdigest()
def fields(tag):
    path=x/(tag+".tsv")
    bill=json.loads((x/(path.name+".bill")).read_text())
    assert bill["code"] == 0 and bill["sha"] == sha(path) and not bill["stderr"]
    meters[tag]=[bill["ns"],bill["peak"],bill["sha"]]
    return [s.split("\t") for s in path.read_text(encoding="utf8").splitlines()]
meters={}
ids=[t.split() for t in (x/"gaps.list").read_text(encoding="utf8").splitlines()]
assert len(ids)==12
for _,p,digest,_ in ids:
    assert sha(x.parent/p)==digest
assert len((x/"held.list").read_text(encoding="utf8").splitlines())==448
table={}
for alt in ("active","claims","trigger","destination"):
    rows=fields(alt+"-gaps")
    for row in rows:
        if row[0]!="A":
            continue
        i=int(row[1])
        assert i%3!=1
        side="pending" if i%3==0 else "next"
        path=(x.parent/ids[i][1]).with_name(side+".ew4save")
        assert sha(path)==row[-1]
    table[alt]=[r for r in rows if r[0]=="A"]
assert all(len(t)==8 and t==table["active"] for t in table.values())
assert meters["active-gaps"][2]==meters["destination-gaps"][2]

trace={}
for alt in ("active","claims","trigger"):
    tape=fields("review-"+alt+"-linked")
    assert [r for r in tape if r[0]=="A"]==table[alt][4:6]
    trace[alt]=[r for r in tape if r[0] in ("L","O") or (r[0]=="C" and r[1]=="14121")]
    assert [r[2] for r in trace[alt] if r[0]=="L"] == ["oep_tactics"]*2
    assert [int(r[4]) for r in trace[alt] if r[0]=="C"] == ([372,372] if alt=="claims" else [0,0])
held=[fields(k+"-held") for k in ("previous","active")]
def stats(t):
    return [sum(int(r[i]) for r in t if r[0]=="S") for i in range(4,11)]
diff=[]
for left,right in zip(*held,strict=True):
    if left==right:
        continue
    if left[0]=="S":
        assert left[:7]==right[:7] and left[8:]==right[8:]
    else:
        assert left[0]=="T" and left[:5]==right[:5] and left[7:]==right[7:]
        diff.append([left[4]!="-1",left[3]!="0",right[5]!="-1"])
queue=[list(map(int,row[1:])) for row in fields("queue-unique")]
summary={"checks":[sha(x/(name+".list")) for name in ("held","gaps","unique","linked")],
         "paired":table["active"],"trace":trace,"held":list(map(stats,held)),
         "observations":[sum(r[0]=="S" for r in t) for t in held],
         "differences":diff,"queue":queue,"measurements":meters}
print(json.dumps(summary,sort_keys=True,indent=2))
