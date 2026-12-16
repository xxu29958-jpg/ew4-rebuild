"""Check the public proof ledger. Optional: recompute it from the sealed paired diagnostics."""
from pathlib import Path
import json
import subprocess
import sys

if not __debug__:
    raise RuntimeError("assertions required")
base=Path(__file__).resolve().parent
d=json.loads((base/"finite258.json").read_text("utf8"))
if len(sys.argv)==2:
    raw=subprocess.check_output([sys.executable,"-I","-B","-S","-X","utf8",base/"audit258.py",sys.argv[1]])
    assert json.loads(raw)==d
n=0
for g in d["groups"].values():
    assert g["before"]-g["after"]==g.get("saved",0)==g.get("old_affected",0)-g.get("new_affected",0)
    assert g["before"]<=96*g["count"] and g["offers"]>=g["count"]
    assert g.get("short",0)<=g.get("fixed",0)<=g.get("tree",0)
    n+=g["count"]
s,c=d["short"],d["controls"]
assert n==369 and s["count"]==18 and c["count"]==183
assert s["nodes"]==[1710,293] and c["nodes"][0]==c["nodes"][1]
assert c["graph"][0]==c["graph"][1]
assert [a-b for a,b in zip(*s["graph"],strict=True)]==[0,0,8926,0,0,0,0,0]
assert all(0<=g[k]["faster"]<=g["count"] for g in (s,c) for k in ("search","review"))
assert all(not e["code"] and len(e["sha"])==64 for e in d["receipts"].values())
print("Verified pairs",n,"reduced",s["count"],"nodes saved",s["nodes"][0]-s["nodes"][1])
