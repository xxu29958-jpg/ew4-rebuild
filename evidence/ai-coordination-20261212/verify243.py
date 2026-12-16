"""Review without the original saves."""
from pathlib import Path
import json

if not __debug__:
    raise RuntimeError("assertions required")
here=Path(__file__).resolve().parent
data=json.loads((here/"coverage243.json").read_text(encoding="utf8"))
old=json.loads((here/"dispatch242.json").read_text(encoding="utf8"))
assert len(data["paired"])==8
assert len({r[-1] for r in data["paired"]})==8
for k in range(4):
    first,second=data["paired"][2*k:2*k+2]
    site,stop=map(int,first[4:6])
    observation,=[case for case in old["relief"] if case["site"]==site and case["first"][0][3]==stop]
    assert [first[-1],second[-1]]==observation["record"][1::2]
    assert list(map(int,second[4:6]))==observation["first"][1][2:4]
    assert first[3]==second[3]=="1" and int(first[6])<=96 and not int(second[6])
assert data["held"]==[[176,77,13,97,0,4,0],[176,77,13,90,0,4,0]]
assert data["observations"]==[448,448]
assert len(data["differences"])==8 and sum(r[2] for r in data["differences"])==1
base=data["trace"]["active"]
for name,tape in data["trace"].items():
    assert [r for r in tape if r[0]!="C"]==[r for r in base if r[0]!="C"]
    assert [int(r[-1]) for r in tape if r[0]=="C"]==([372,372] if name=="claims" else [0,0])
assert base[0][0:8]==["O","14121","121","13","14985","121","oep_accepted","5"]
assert base[1][2]=="oep_tactics"
for row in data["queue"]:
    assert row[0]==row[1] and row[2]==row[3] and row[4]==row[5]==row[2]+1
    assert all(row[6:8]+row[10:14]) and row[-1]
meters=data["measurements"]
assert meters["active-gaps"][2]==meters["destination-gaps"][2]
print("4 live cases, 8 exact plans, 448 archived cuts,",sum(row[2] for row in data["queue"]),"actions per mode")
