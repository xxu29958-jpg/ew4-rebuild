from pathlib import Path
import sys,json
q,root,assets,here,origin=map(Path,sys.argv[1:])
sys.path.insert(0,str(here))
from start145 import table,run,sha
obs=json.loads((q/'selection.json').read_bytes())
old=json.loads((q/'cards.json').read_bytes())
controls=set()
for kind in ('hold_line','counter_reinforce','restore_link','counter_push','depth_fallback','no_available_unit','uncontested'):
    rows=[h for h,z in old.items() if h not in obs and any(r[15]==kind for r in z[2])]
    controls.update(rows[:2])
keys=obs.keys()|controls
feed=[r for r in table(origin/'inputs.txt') if r[0] in keys]
assert len(feed)==len(keys)
run(root,assets,"96",root/"build/probe.exe",96,0,feed)
with (root/'96/actor-digest').open('x') as f:f.write(sha(root/'96/detail.tsv.actors'))
print(len(obs),len(controls),len(feed),sha(root/'96/detail.tsv.actors'))
