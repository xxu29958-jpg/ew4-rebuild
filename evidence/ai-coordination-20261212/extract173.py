"""Bind the enablement arms to original receipts. Supply the 173 working path last."""
from pathlib import Path
import json
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from compare173 import (active, live, both, only_amount, only_option, keys,
                        seen, rows, controls, impacts, same, out)

def report():
    class_id={k:i for i,k in enumerate(keys)}
    assert len(class_id)==len(keys)
    gate=[[class_id[k],int(k in seen),*values] for k,*values in rows]
    pairs=[]
    for h,z in both.items():
        a=active[h]
        g=live[h]
        assert g["H"][0].digest==a.brief[26] and g["J"][0].digest==a.brief[27]
        assert not g["F"][0].rejected
        columns=[]
        for arm in (a, only_amount.get(h), only_option.get(h), z):
            if arm is None:
                columns.append(None)
                continue
            assert arm.chosen==a.chosen and arm.brief[21:28]==a.brief[21:28]
            sheets=[[int(c[1]),int(c[5]),int(c[6]),int(c[8]),int(c[14]),c[15]]
                    for c in arm.candidates]
            trials=[[int(e[j]) for j in (2,3,4,5,8,9)] for e in arm.events if e[:2]==["E","4"]]
            columns.append(dict(bill=list(map(int,arm.brief[14:20])),rows=sheets,trials=trials,
                                exact=same(a,arm)))
        pairs.append(dict(id=class_id[h],turn=int(a.brief[5]),country=a.meta[10],
                          seen=h in seen,control=h in controls,actions=len(g["A"]),
                          panels=columns))
    assert len(impacts)==8
    return dict(n=len(active),measured=len(keys),screen=len(seen),gate=gate,checks=pairs)

if __name__=="__main__":
    with (out/"public/link173.json").open("x",encoding="utf8",newline="\n") as f:
        print(json.dumps(report(),separators=(",",":"),ensure_ascii=False),file=f)
