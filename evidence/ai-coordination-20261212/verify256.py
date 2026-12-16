"""Independent forward pass for the live-plan join and public balance checks."""
from collections import Counter
from pathlib import Path
import hashlib
import json
import sys


if not __debug__:
    raise RuntimeError("Assertions required")
base=Path(__file__).resolve().parent
payload=json.loads((base/"handover256.json").read_text("utf8"))
old=json.loads((base/"rights254.json").read_text("utf8"))
sealed={a["playback"]["info"]["sha"]:a for c in old["games"]["cases"] for a in c["arms"] if a["playback"]}


def forward(path,b):
    assert hashlib.sha256(path.read_bytes()).hexdigest()==b["proof"]
    pending={}
    n=Counter()
    single=Counter()
    previous={}
    matches=Counter()
    total=active=0
    with path.open(encoding="utf8") as stream:
        for row in stream:
            a=row.split()
            if a[0]=="G":
                _,step,seat,index,slot,src,u,action,via,dst,condition,capture,options=map(int,["0",*a[1:]])
                name=["wait","active","active","active"][action]
                if condition: name="conditional"
                planned=[(src,), (src,dst), (src,via,-1), (src,via,dst)][action]
                assert u not in pending
                pending[u]=(name,planned,options)
                total+=1
                active+=action!=0
            elif a[0]=="P" and not int(a[13]):
                for name,_,options in previous.values():
                    n["last_"+name+"_missing"]+=1
                    if options==1: single["only_wait_missing"]+=1
                assert not pending
                previous.clear()
            elif a[0]=="P" and a[4]!="none":
                src,u,kind,via,dst=map(int,a[14:19])
                real=(src,) if kind==65568 and via==src else (src,via) if kind==65584 else (src,via,dst)
                if kind==65616: real+=("card",)
                if u in previous:
                    name,planned,options=previous.pop(u)
                    result="same" if planned==real else "different"
                    n["last_"+name+"_"+result]+=1
                    if options==1: single["only_wait_"+result]+=1
                if pending:
                    name,planned,_=pending.pop(u)
                    assert planned==real
                    matches["hold" if len(real)==1 else "open"]+=1
                    previous.update(pending)
                    pending.clear()
    assert not pending and not previous
    assert total==b["genomes"]["slots"] and active==b["genomes"]["moves"]
    assert single==Counter(b["only"])
    assert n==Counter({k:v for k,v in b["last"].items() if k.rsplit("_",1)[1] in {"same","different","missing"}})
    assert all(b["genomes"][k]==v for k,v in matches.items())


def count(k,v): return sum(b[k].get(v,0) for b in payload.values())


for label,b in payload.items():
    prior=sealed.pop(b["proof"])
    N,L,X,S,H,G,K,Z=(b[k]for k in ("national","local","cost","settlement","handoff","genomes","operators","balances"))
    assert b["steps"]==prior["steps"]
    assert N["nodes"]==prior["playback"]["nodes"]==N["chosen_nodes"]+N["other_nodes"]<=96*N["reviews"]
    assert N["filtered_nodes"]==0 and N["offers"]==N["chosen"]+N["other"]+N["filtered"]
    assert S["first"]+S["follow"]+S["advisor"]==prior["commands"]
    assert S["follow"]==S["follow_3"]+S["follow_4"]
    assert S["first"]+S["wait"]+S["end"]==S["opportunities"]==K["local_plan_seed"]
    assert S["end"]==N["reviews"]==N["chosen"]
    assert sum(v for k,v in Z.items() if k.endswith("_count") and not k.startswith("other"))==prior["commands"]
    assert H["read_sectors"]+H["not_observed"]==H["directives"]
    assert H["prior_roles"]==H["kept"]+H["redirected"]+H["left_list"]
    assert H["prior_started"]==H["kept_started"]+H["redirected_started"]+H["left_started"]
    assert H["reserve_observed"]==H["reserve_planned"]<=H["bindings"] and not H["reserve_changed"]
    assert G["other_binding"]==0 and G["open"]+G["hold"]==X["calls"]==S["oep_tactics"]
    assert G["open"]==L["oep_accepted"] and G["hold"]==L["oep_explicit_wait"]
    assert K["oep_deferred_checked"]==X["deferred"]<=X["replay"]
    assert K.get("oep_deferred_selected",0)+K.get("oep_vacant_selected",0)==X["late_better"]
    assert X["max_eval"]<=52 and X["max_second"]<=10 and X["max_third"]<=10
    assert sum(v for k,v in b["mentions"].items()
               if k.rsplit("_",1)[1] in {"same","different","missing"})==G["slots"]-X["calls"]
    if len(sys.argv)==2:
        forward(Path(sys.argv[1])/"readback"/(label+".tsv"),b)
assert not sealed and len(payload)==5
assert count("national","nodes")==114783 and count("settlement","follow")==1085
assert count("cost","calls")==12404 and count("genomes","multi")==4864
assert count("genomes","all_match")==1008 and count("genomes","hold_blocked")==1
print("verified",len(payload),"streams",sum(b["steps"]for b in payload.values()),"ticks",
      "including forward join" if len(sys.argv)==2 else "summary")
