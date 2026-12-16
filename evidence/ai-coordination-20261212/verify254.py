"""Public identities. Optionally replay just the private ledger, without games."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys

if not __debug__:
    raise RuntimeError("Enable checks")
here=Path(__file__).resolve().parent
raw=(here/"rights254.json").read_bytes().replace(b"\r\n",b"\n")
assert hashlib.sha256(raw).hexdigest()=="d22eb62a2d856d253cc11eb70f6b095af8c784d78e88c72f51a43bd2fe153eaf"
d=json.loads(raw)
if len(sys.argv)>1:
    repeat=subprocess.check_output([sys.executable,"-B","-S","-I","-X","utf8",str(here/"audit254.py"),sys.argv[1]])
    assert d==json.loads(repeat)
checks=d["checks"]
p=checks["counts"]
assert checks["cases"]==p["single"]+p["multi"]+p["continuous"]+p["discrete"]+p["partial"]==5120
assert p["unresolved"]+p["incompatible"]==p["partial"]==256 and p["max_outcomes"]<=96
assert p["common_evaluations"]<=p["common_checks"] and 0<p["upper_slack"]<=2*p["relaxed"]
q=d["inputs"]
assert 0<q["changed"]<=q["exposed"]<=q["affected"]<=q["controls"]<=q["total"]
assert 0<q["opened"]<=q["extra"]<=q["sites"]<=q["repeated"]<=q["claims"]
assert sum(q["classification"].values())==sum(q["sectors"].values())==q["extra"]==553
assert q["pairs"]["menu"]==q["pairs"]["rng"]==0 and q["pairs"]["order"]==2
assert q["held"]["project"]["cases"]==q["held"]["unique"]==102
assert d["receipts"]["original.tsv"]["sha"]==d["receipts"]["corrected.tsv"]["sha"]==q["held"]["equal"]
assert q["spent"][0]["offers"]==q["spent"][1]["offers"]
for m in [*q["spent"],q["held"]["project"]]:
    assert 0<m["nodes"]<=96*m["cases"] and m["capacity"]<=m["active"]
assert all(v["code"]==0 and not v["stderr"] and v["ns"]>0 and v["peak"]>0 for v in d["receipts"].values())
a,b=d["games"]["cases"]
dual=d["games"]["interactions"]
assert a["choices"]==[4,7] and b["choices"]==[10,2]
for t in (a,b,dual["2"],dual["3"]):
    assert all(0<v<=96 for v in t["nodes"]) and not t["result"]["rng"]
    assert bool(t["first"][1:]==[[],[]])==(not t["result"]["commands"])
assert not dual["2"]["identical"] and dual["2"]["step"]==197 and dual["2"]["first"][0]==43
assert dual["3"]["identical"] and dual["3"]["step"]==209 and dual["3"]["first"][0]==60
for case in (a,b):
    for arm in case["arms"]:
        assert arm["steps"]>=arm["commands"]
        for country,person in arm["actors"].items():
            assert person["force"][0]==case["arms"][0]["actors"][country]["force"][0]
            assert person["cash"][0]==case["arms"][0]["actors"][country]["cash"][0]
            assert len(person["force"])==len(person["transfers"])==len(person["cash"])==9
        trace=arm["playback"]
        if trace:
            assert trace["counts"]["R"]*96>=trace["nodes"]
            assert [line[1] for line in trace["focal"]]==list(range(36,45))
            assert all(v[2:]==[0,1,0,0] for v in trace["focal"][:3])
            assert trace["focal"][-1][2:]==[2,1,1,1]
items=a["arms"]+b["arms"]
assert len({arm["end"] for arm in items})==sum(bool(t["playback"]) for t in items)==5
assert sum(arm["steps"] for arm in items)==93057
assert sum(arm["steps"] for arm in items if arm["playback"])==77547
assert a["arms"][1]["actors"]==a["arms"][3]["actors"]
print("Verified one-time value bounds, shared masses, interventions and end states")
