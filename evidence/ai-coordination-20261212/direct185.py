"""Verify the actual search and plan bindings on the uninstrumented rules."""
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from exact185 import exact,updated,after,used,diff,changed,controls,collect,assets,out,same
universe=changed|{k for k in used if updated[k].brief[18]!=after[k].brief[18]}
for sample in (used-diff,controls,{k for k in diff if exact[k].meta[7]=='0'},{k for k in diff-universe if exact[k].meta[7]=='1'}):
    universe.update(sorted(sample)[:6])
plain=collect(out/'direct',[k for k in exact if k in universe],assets)
assert all(same(z,exact[h]) and z.summary==exact[h].summary and z.directives==exact[h].directives for h,z in plain.items())
if __name__=="__main__":print("plain",len(plain))
