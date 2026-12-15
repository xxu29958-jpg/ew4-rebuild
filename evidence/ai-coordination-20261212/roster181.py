from pathlib import Path
import sys
passed,outdir=map(Path,sys.argv[14:]);sys.argv=sys.argv[:14]
from collections import Counter
import io,contextlib
sys.path.insert(0,str(Path(sys.argv[13])/'public'))
with contextlib.redirect_stdout(io.StringIO()):
 from paths178 import *

from collections import defaultdict
import subprocess,json
candidate=active|arm
q,asset=outdir,passed
all_inputs={k:(h,p) for k,h,p in (r.split('\t') for r in (Path(sys.argv[2])/'inputs.txt').read_text().splitlines())}
roots={k:z for k,z in candidate.items()if any(len(r)>7 and int(z.candidates[int(r[1])][5])for r in z.directives)}
print('scoped',len(roots))
if not (q/'rosters.tsv').is_file():
    feed=''.join('\t'.join((k,*all_inputs[k]))+'\n' for k in roots)
    subprocess.run([q/'read.exe',asset,q/'rosters.tsv'],input=feed.encode(),check=True)
ranks=defaultdict(lambda:defaultdict(list))
for line in (q/'rosters.tsv').read_text().splitlines():
    k,*details=line.split()
    seat,sec,uid,tile,hp,able,land,move=map(int,details)
    assert seat==int(roots[k].brief[6])
    ranks[k][sec].append((hp,uid,tile,able,land,move))
selections={}
all_seen=Counter()
for k,z in roots.items():
    lookup={}
    for source,line in ranks[k].items():
        for col in (3,4):
            rows=[r for r in line if r[col] and r[0]>0]
            if not rows: continue
            hp,uid,t,*_=max(rows,key=lambda x:x[0])
            lookup[uid]=source
    hits=[]
    for _,slot,dst,mission,goal,start,renew,*ids in z.directives:
        for uid in map(int,ids):
            if uid not in lookup or lookup[uid]==int(dst):continue
            record=z.candidates[int(slot)]
            if not int(record[5]):continue
            src=lookup[uid]
            hits.append((int(slot),src,int(dst),uid,record[15],z.brief[19]==slot))
            all_seen[record[15]]+=1
    if hits:selections[k]=hits
print('intersections',len(selections),sum(map(len,selections.values())),all_seen,sum(any(x[-1] for x in a)for a in selections.values()))
for name,v in (('selection.json',selections),('cards.json',{k:[z.brief[19],z.summary[3],z.candidates,z.directives]for k,z in candidate.items()})):
    if not (q/name).exists():(q/name).write_text(json.dumps(v),encoding='utf8')
