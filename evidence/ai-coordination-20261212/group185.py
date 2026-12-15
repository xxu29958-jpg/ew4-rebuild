"""Build the paired, anonymous portfolio evidence on both sides of the scheduler threshold."""
import sys,runpy,contextlib,io,json
from pathlib import Path
here,first,second,early=map(Path,sys.argv[1:5])
sys.path[:0]=[str(here),str(Path(__file__).resolve().parent)]
with contextlib.redirect_stdout(io.StringIO()):ref=runpy.run_path(str(here/'verify-cross130.py'))
budget=ref["budget"]
from collections import Counter
def scores(file):
 out={}
 for block in budget["groups"]([file]):
  key,info,front,arm=budget["measure"](block)
  case,mask,op=key
  if mask.bit_count() not in (0,8):continue
  out[case,mask,op]=[arm.paid,arm.stage2_ids,arm.stage3_ids,arm.completed4,arm.discarded,arm.winner]
 return out

a=scores(first/'panel.tsv')|scores(second/'oldwide.tsv')
b=scores(second/'panel.tsv')|scores(second/'newwide.tsv')
assert a.keys()==b.keys()

import csv
def save(name,thing):
    with (second/'public'/(name+'.json')).open('x',encoding='ascii',newline='\n')as f:
        print(json.dumps(thing,separators=(',',':')),file=f)
def observations(file):
 result=[]
 checks=[]
 active=False
 with file.open(encoding="utf8")as f:
  for r in csv.reader(f,delimiter='\t'):
   if r[0]=='T':
    active=r[4]!='0'
    if active:
     pool=[list(map(int,[x.split(',')[j] for j in (0,2,3,5,6,7)]))for x in r[13:]]
     cur=[r[1],*map(int,[r[i]for i in (2,3,4,5,7,8,10,12)]),pool,[],[]]
     result.append(cur)
   elif active:
    if r[0]=='V':cur[-1].append(list(map(int,r[1:])))
    elif r[0]=='X':checks.append([len(result)-1,*map(int,r[1:])])
    elif r[:2]==['E','2']:cur[-2].append(list(map(int,r[2:7]+r[8:10])))
    else:assert r[:2]==['E','0']
 return result,checks

before=observations(early/'read.tsv')[0]
assert before==json.loads((here/'tree179.json').read_bytes())[1]
end=observations(second/'final.tsv')[0]
assert len(a)==len(b)==10901 and a.keys()==b.keys()
assert len(end)==len(before)==264
assert set(x[0]for x in before)==set(k for k,m,t in a)
def wide():
    cases=sorted(set(k for k,m,t in a))
    return dict(inputs=cases,rows=[[cases.index(k),m,t,a[k,m,t],b[k,m,t]]for k,m,t in sorted(a)])
save("wide185",wide())
save("tree185",end)
print(len(end),len(a))
