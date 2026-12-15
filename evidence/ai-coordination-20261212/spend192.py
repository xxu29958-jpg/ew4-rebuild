"""Supplement the historical selection using the archived binaries, limited to newly eligible rows."""
import sys,json
from pathlib import Path
from collections import Counter
if not __debug__:raise RuntimeError("enable assertions")
args=sys.argv
here,p184,p185,p192=map(Path,(args[1],args[16],args[17],args[19]))
sys.argv=args[:19]
sys.path.insert(0,str(here))
from scope186 import current,obtained,sha,index,collect,comparable
from exact185 import used,updated,validate,entries,seats
from load184 import arm,scope,eligible,charges
from strategy_lab.batches import Charge
sys.argv=args
assets=Path(args[20])if len(args)>20 else None
targets=[k for k in updated if k in eligible-arm.keys()]
assert len(eligible)==408 and len(targets)==2 and not set(targets)&obtained.keys()
def load_new(key,prior):
    import shutil
    folder=p192/key
    bound=folder/"build/probe.exe"
    source=prior/"build/probe.exe"
    if assets and not bound.exists():
        bound.parent.mkdir(parents=True)
        shutil.copyfile(source,bound)
    assert sha(source)==sha(bound)==json.loads((prior/"96/identity.json").read_bytes())["binary"]
    data=collect(folder,targets,assets)
    validate(data)
    files=sorted((folder/"96").glob("detail.tsv.*"))
    if files:
        seal=folder/"96/extra.sha256"
        if assets and not seal.exists():
            with seal.open("x")as f:print(*map(sha,files),file=f)
        assert seal.read_text().split()==list(map(sha,files))
    return data
early=load_new("early",p184)
later=load_new("later",p185/"later")
actual=load_new("exact",p185/"exact")
plain=load_new("plain",p185/"direct")
for k,z in actual.items():
    assert all(sha(Path(index[k]))==v[k].brief[1] for v in (updated,early,later,actual,plain))
    assert z.brief[:28]==plain[k].brief[:28] and z.candidates==plain[k].candidates and z.events==plain[k].events
    assert all(updated[k].brief[21:28]==v[k].brief[21:28]for v in (early,later,actual))
    if __name__=="__main__":print(k,[v[k].brief[14:20] for v in (updated,early,later,actual)])
corrected=current|actual
