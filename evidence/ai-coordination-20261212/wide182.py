"""Fill only the missing third-ply observations. Compare to the matched source recorded before #142."""
from pathlib import Path
from collections import Counter
from contextlib import redirect_stdout
import io,sys
args=sys.argv
sys.argv=args[:14]
here,origin=Path(args[1]),Path(args[2])
prior,root=map(Path,args[14:16])
asset=Path(args[16]) if len(args)>16 else None
sys.path.insert(0,str(here))
with redirect_stdout(io.StringIO()):
    from paths178 import active,arm
    sys.argv=[args[0],here,origin,prior,root]
    sys.path.insert(0,str(Path(__file__).resolve().parent))
    from scope182 import a,b,read,table,run,sha
sys.argv=args
archive=active|arm
extra=root/'extra'
replies={k for k,z in archive.items() if k not in a and any(
    c[15] not in ('','uncontested','ply1_screened') for c in z.candidates)}
# If no binding was retained, a truncated search could still have tried the affected option.
edges={k for k,z in archive.items()if k not in a and z.stats['incomplete']}
wanted=replies|edges
if asset and not (extra/'96').exists():
    extra.mkdir(exist_ok=True)
    import shutil
    (extra/'build').mkdir()
    shutil.copyfile(root/'build/probe.exe',extra/'build/probe.exe')
    data=[r for r in table(origin/'inputs.txt')if r[0] in wanted]
    assert len(data)==len(wanted)
    run(extra,asset,"96",extra/"build/probe.exe",96,0,data)
    with (extra/'96/actor-digest').open('x')as f:f.write(sha(extra/'96/detail.tsv.actors'))
late,signals=read(extra)
assert late.keys()==wanted and not late.keys() & b.keys()
assert sha(extra/'build/probe.exe')==sha(root/'build/probe.exe')
prior_arm=archive|a
updated=prior_arm|b|late
diff={h for h in wanted if prior_arm[h].events!=late[h].events}
chosen={h for h in wanted if prior_arm[h].chosen!=late[h].chosen}
if __name__=="__main__":
    print(len(archive),len(a),len(replies),len(edges-replies),len(diff),len(chosen))
    print(Counter(j for k,v in late.items()for j in range(28)if v.brief[j]!=archive[k].brief[j]))
    print(Counter(j for k,v in late.items()for left,right in zip(v.candidates,archive[k].candidates,strict=True)
                  for j in range(len(left))if left[j]!=right[j]))
    print('events',sorted(diff)[:9],'choices',sorted(chosen)[:7])
