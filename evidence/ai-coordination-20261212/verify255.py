"""Check prefix, intervention and actual decision differences (private data optional)."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys

if not __debug__:
    raise RuntimeError("Enable checks")
here=Path(__file__).resolve().parent
raw=(here/"target255.json").read_bytes().replace(b"\r\n",b"\n")
assert hashlib.sha256(raw).hexdigest()=="41c5eae4b45c5c54706f123455ff9a40dbc0362dc7606538bd0552a4a7a3cf7a"
d=json.loads(raw)
if len(sys.argv)>1:
    other=subprocess.check_output([sys.executable,"-B","-S","-I","-X","utf8",here/"audit255.py",sys.argv[1]])
    assert json.loads(other)==d
a,b=d["opening"],d["revised"]
assert a["calls"]==b["calls"]==a["unbound"]+a["same"]==89
assert a["states"]==b["states"]==14 and a["unbound"]==a["stationary"]==18
assert a["deltas"]=={"0":33,"1":30,"2":26} and b["deltas"]=={"0":89}
assert a["improved"]==52 and b["improved"]==0
assert d["native"]["bindings"]==[5,0] and d["distinct"]==24
assert [case["result"]["score_or_trace"]for case in d["split"]]==[1,10,11]
assert d["native"]["score"]=={"-2":11,"-1":12,"0":266}
for t in [*d["split"],d["native"],d["unseen"]["states"],d["checkpoint"]["states"],d["prior"]["states"]]:
    assert all(n==0 for k,n in t["result"].items() if k!="score_or_trace")
    for k in ("cases","offers","nodes","active","capacity"):
        assert t["before"][k]==t["after"][k]
    assert 0<t["before"]["nodes"]<=96*t["before"]["cases"]
    assert sum(t["score"].values())==t["before"]["offers"]
assert not d["unseen"]["exposure"]["calls"] and d["unseen"]["states"]["before"]["cases"]==195
assert d["receipts"]["other-current"]["sha"]==d["receipts"]["other-replicate"]["sha"]
assert d["checkpoint"]["exposure"]["deltas"]=={"5":1}
assert d["prior"]["exposure"]["deltas"]=={"39":1}
x,y=d["prior"]["routes"]
assert x[:3]==y[:3] and x[4]==y[4] and x[3]!=y[3] and x[6]==4 and y[6:]==[99,0]
assert all(v["code"]==v["stderr"]==0 and min(v["ns"],v["peak"])>0 for v in d["receipts"].values())
print("Verified local effects against paid routes, controls and actual decisions")
