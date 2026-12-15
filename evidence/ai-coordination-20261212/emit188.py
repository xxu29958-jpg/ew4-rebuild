"""Emit only previously missing settlement facts for the two action ledgers."""
import sys,json
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from run188 import items,raw,root
def facts(j):
    s,i,g,job=items[j]
    before=g["I"][0]
    u=raw[j]
    (receipt,)=u["B"]
    pays=g["B"]
    assert len(pays)==2
    assert list(pays[1][2:5])==receipt[:3]
    assert u["L"]==[list(x[2:])for x in g["L"]if x.tick==pays[1].tick]
    assert u["D"]==[[x.sector,x.priority,x.gold,x.ind,x.food]for x in g["D"]]
    assert [x[0]for x in u["C"]]==[r[0]for r in job[3:]]
    assert before.player==receipt[4]
    return dict(group=s,index=i,source=before.source[:16],end=g["F"][0].digest,
                balances=[x[2:]for x in g['L']if x.tick==pays[0].tick],
                ledger={k:u[k]for k in "CWGBLD"})
if __name__=="__main__":
    data=[facts(j)for j in range(len(items))]
    with (root/'public'/'cash188.json').open('x',encoding='ascii',newline='\n')as f:
        print(json.dumps(data,separators=(',',':')),file=f)
