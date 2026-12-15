"""Only those staged calls on which exact reuse had an opportunity."""
import sys
from pathlib import Path
inputs=sys.argv
prior,out=map(Path,inputs[16:18])
art=out/inputs[18]
sys.argv=inputs[:17]
sys.path.insert(0,str(prior/'public'))
sys.path.insert(0,str(Path(__file__).resolve().parent))
from load184 import updated,arm,used,changed,table,sha,load,run,origin
from paths178 import plans,index
from projection167 import projections
from audit145 import check_arm
from compare173 import same
from collections import Counter
sys.argv=inputs
assets=Path(inputs[19]) if len(inputs)>19 else None
targets=[k for k in arm if k in used and updated[k].meta[7]=='1']
def collect(art,targets,assets):
    if assets and not (art/"96").exists():
        run(art,assets,"96",art/"build/probe.exe",96,0,[[k,updated[k].brief[1],index[k]] for k in targets])
    subset=load(art,'96',targets,{h:updated[h].brief for h in targets},96,0)
    for k,v in subset.items():
        u=updated[k]
        assert v.pool==u.pool and v.directives==u.directives and v.brief[:14]==u.brief[:14] and v.route==u.route
        v.projections=projections(v,plans[k])
    check_arm(subset)
    return subset
def seats(z):
    return {int(c[1])for c in z.candidates if c[8]=='3'}
base={k:updated[k]for k in targets}
wider={k:arm[k]for k in targets}
alt=collect(art,targets,assets)
def stats(study):
    a={k for k,v in study.items()if seats(v)!=seats(base[k])}
    b={k for k,v in study.items()if int(v.brief[18])<int(base[k].brief[18])}
    c={k for k,v in study.items()if v.chosen!=base[k].chosen}
    return ([sum(int(v.brief[t])for v in study.values())for t in (14,16,17,18)],len(a),len(b),len(c),sorted(c)[:2],sorted(a|b)[:1])
if __name__=="__main__":
    for a in (base,wider,alt):print(len(a),stats(a))
