"""Check the public accounting identities. With a private directory replay just the audit."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys

if not __debug__:
    raise RuntimeError("Enable checks")
here=Path(__file__).resolve().parent
raw=(here/"refresh253.json").read_bytes().replace(b"\r\n",b"\n")
assert hashlib.sha256(raw).hexdigest()=="eee02d1c70eaa844c33276ca2afdab2a5d5cfd2e449e6e1b98f516f890b621aa"
d=json.loads(raw)
if len(sys.argv)>1:
    repeat=subprocess.check_output([sys.executable,"-B","-S","-I","-X","utf8",str(here/"audit253.py"),sys.argv[1]])
    assert d==json.loads(repeat)
old,new=d["baseline"],d["revised"]
assert old["cases"]==new["cases"]==d["states"]==569 and old["offers"]==new["offers"]==5336
assert old["active"]==new["active"]==568 and d["natives"]==80
for arm in old,new:
    assert 0<arm["nodes"]<=96*arm["active"]
    assert all(0<=n<=c and n<=arm["cases"] for n,c in zip(arm["support"],arm["counts"],strict=True))
    assert arm["support"][1]==d["two"]==270 and arm["support"][3]==50
    assert arm["support"][14]==40 and arm["support"][17]==2
for group in (d,d["separate"]):
    assert group["reversed_old"]["order"]==3 and not any(group["reversed_new"].values())
    assert group["full"]["menu"]==group["full"]["rng"]==0
    assert group["full"]["state"]==group["full"]["winner"]==group["full"]["order"]
assert d["pressure"]["order"]==d["pressure_later"]["order"]==0
assert d["pressure"]["score_or_trace"]==21 and d["split"]==50
pairs=d["pairs"]
assert len(pairs)==d["full"]["order"]==23 and d["normalized"][0]==13
assert sum(p["random"] for p in pairs)==d["pulse"]["rng"]==10
assert sum(p["same"] for p in pairs)==sum(p["identical"] for p in pairs)==5
assert sum(p["first"][3:]!=[[],[]] for p in pairs)==d["pulse"]["commands"]==18
assert sum(p["changes"]["lead"]>0 for p in pairs)==2
assert sum(p["changes"]["assignment"]>0 for p in pairs)==20
assert sum(p["changes"]["target"]>0 for p in pairs)==17
arms=[arm for p in pairs for arm in p["arms"]]
assert sum(arm["steps"] for arm in arms)==150987
for p in pairs:
    assert p["gates"][0]!=p["gates"][1] and all(0<n<=96 for n in p["charge"])
    left,right=p["arms"]
    assert left["force"][0]==right["force"][0] and left["cash"][0]==right["cash"][0]
    for arm in (left,right):
        for j in (1,2):
            assert arm["attack"][j]+arm["defend"][j]==sum(z[j-1] for z in arm["exchange"].values())
        assert len(arm["mission"])==len(arm["reserves"])==4
        assert all(0<=cross<=total for total,cross in arm["reserves"])
one=[p for p in pairs if p["representative"]==p["index"]]
assert len(one)==d["separate"]["full"]["order"]==22 and d["separate"]["pulse"]["commands"]==17
print("Verified simultaneous forecasts, preserved orders and paired outcomes")
