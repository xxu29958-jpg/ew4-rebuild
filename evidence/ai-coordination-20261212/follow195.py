"""Read the two handoffs. Do not schedule follow-up when both are identical."""
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from run195 import *
windows={}
for j,slots in sorted(duos.items(),key=lambda v:v[0]!=425):
    rows=[refs[j,i]for i in slots]
    if rows[0][-2]==rows[1][-2]:
        assert compare(j)[3]
        continue
    groups=play(dest,assets,j,rows) if assets else responses(dest,j,rows)
    windows[j,194]=dict(zip(slots,groups,strict=True))
    for i,p in zip(slots,groups,strict=True):
        y=records[j,i][0]
        assert p["I"][0].rng==y["F"][0].rng
        assert all(r.seat!=y["I"][0].seat for r in p["B"])
    if __name__=="__main__":
        a,b=groups
        print(j,len(a["A"]),len(b["A"]),a["A"]==b["A"],a["N"]==b["N"],b["I"][0][1:5],b["E"][0][1:5],a["F"][0].why,b["F"][0].why,flush=True)
assert len(windows)==23
review()
