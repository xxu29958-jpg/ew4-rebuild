"""Verify disjoint categories. An optional acquisition root independently binds the raw ledgers."""
from collections import Counter
from pathlib import Path
import json
import sys

if not __debug__:
    raise RuntimeError("assertions required")
here=Path(__file__).resolve().parent
data=json.loads((here/"nodes257.json").read_text("utf8"))
if len(sys.argv)==2:
    sys.path.insert(0,str(here))
    from audit257 import collect
    root=Path(sys.argv[1])
    assert collect(root/"signals244",root/"frontier241",None)=={k:v for k,v in data.items() if k!="check"}


def balance(b):
    assert b["winner"]+b["others"]==b["charged"]
    assert b["charged"]+b["unspent"]==b["reviews"]*96
    assert b["legal"]<=b["offers"]
    assert b["graph_1"]<=b["graph_0"] and b["graph_3"]<=b["graph_2"]


all_cost=Counter()
all_sensitivity=Counter()
for k in ("initial","next"):
    b=data[k]["cost"]
    balance(b)
    assert b["charged"]==sum(b[j] for j in ("screen","screen_promoted","contender",
                                                "contender_promoted","final","lost_peer","unfinished"))
    assert b["stage_1"]+b["stage_2"]+b["stage_3"]==b["legal"]
    assert b["attempts"]-b["unfinished_attempts"]==b["visits"]
    assert b["attempted_last"]==b["unfinished_attempts"]
    q=data[k]["sensitivity"]
    assert b["visits"]-b["support"]==b["screen_promoted"]+b["stage_3"]+b["lost_peer_attempts"]
    assert q["certified"]+q["ambiguous"]==q["bounded"]
    assert q["no_start"]+q["no_proof"]+q["bounded"]==q["partial"]
    assert q["deletions"]==b["complete_panels"]
    assert q["complete_rows"]+b["stage_1"]+b["stage_2"]==b["support"]
    assert q["new"]==0 and q["any"]<=q["switch"] and q["information"]<=q["diff_information"]
    all_cost.update(b)
    all_sensitivity.update(q)
b=data["tree"]
balance(b)
assert b["screen"]+b["visits"]+b["response"]+b["reply"]+b["terminal"]==b["charged"]
assert b["depth_1"]+b["depth_3"]+b["depth_4"]==b["visits"]
assert all_cost["charged"]==26860 and all_sensitivity["certified"]==14
assert all_cost["reviews"]==288 and b["charged"]==6860 and b["reviews"]==72
assert data["check"]["tests"]==6657
print("Verified",all_cost["attempts"]+b["attempts"],"trials",all_cost["charged"]+b["charged"],"charges")
