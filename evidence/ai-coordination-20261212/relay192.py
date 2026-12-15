"""Inspect the archived alternative rule with the same billing decomposition."""
from pathlib import Path
from collections import Counter
import csv,sys
if not __debug__:raise RuntimeError("keep checks enabled")
sys.path.insert(0,str(Path(sys.argv[1])/"tools"))
from strategy_lab.batches import Charge
def totals(folder):
    sums=Counter()
    with (folder/"actions.tsv").open(encoding="utf-8")as f:
        actions=list(csv.DictReader(f,delimiter="\t"))
    with (folder/"charges.tsv").open(encoding="utf-8")as f:
        rows=list(csv.DictReader(f,delimiter="\t"))
    for i,a in enumerate(actions):
        if a["mode"]!="staged_shared_panel_ply4":continue
        cursor=0
        for t in rows:
            if int(t["turn"])!=i:continue
            e=Charge(*(int(t[k])for k in "phase offer draw before after limit cached value".split()),bool(int(t["complete"])))
            assert e.before==cursor and e.before<=e.after<=e.limit<=96
            cursor=e.after
            bill=e.after-e.before
            sums.update(charges=1,paid=bill,fresh=(bill>0 and not e.reused),later=e.followup_cost,
                        one=(e.reused!=0 and bill==1))
        assert cursor==int(a["nodes"])
        sums["decisions"]+=1
    assert sums["paid"]==sums["fresh"]+sums["later"]
    print(dict(sums))

if __name__=="__main__":totals(Path(sys.argv[2]))
