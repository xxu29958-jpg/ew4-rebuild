"""Assemble an anonymized report from local, read-only receipts."""
from pathlib import Path
import csv, hashlib, json, sys
from collections import Counter

if not __debug__:
    raise RuntimeError("Checks required")
x=Path(sys.argv[1])
def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def read251(file):
 data={}
 for line in file.read_text().splitlines():
  p=line.split()
  if p[0]=='B':
   k=p[1]
   assert k not in data
   rec={'B':p[2:],'R':[],'C':[],'Q':[]}
   data[k]=rec
  elif p[0]=='E':
   assert 'E' not in rec
   rec['E']=p[1:]
  else: rec[p[0]].append(tuple(map(int,p[1:])))
 return data
readout=read251(x/'discovery.out')
diff={t:[q for q in d['Q'] if q[-2]!=q[-1]] for t,d in readout.items() if any(q[-2]!=q[-1] for q in d['Q'])}

baseline, fixed=[read251(x/(f+'.paired')) for f in ('frozen','research')]
def invariants(readout,baseline):
 for t, arm in baseline.items():
  d=readout[t]
  assert [arm[k] for k in ('B','R','C')]==[d[k] for k in ('B','R','C')],t
  assert arm['E'][4:]==d['E'][4:] and arm['E'][0]==d['E'][0]
def result(d):
 return d['B'][0],d['B'][1],len(d['C']),d['C'][:1],d['C'][-1:] if d['C'] else [],d['E'][0],d['E'][4]
invariants(readout,baseline)
n0,n1=[read251(x/(f+'.single')) for f in ('frozen','research')]
b0,b1,b2=[read251(x/f'light{f}.full') for f in (0,1,2)]
assert b1==b2
for p in (n0,n1,b0,b1,b2): assert set(p)==set(diff)
for kk in diff:
 for n,b in [(n0[kk],b0[kk]),(n1[kk],b1[kk])]:
  assert n['B']==b['B']
  assert n['C']==b['C'][:len(n['C'])]


dest=x/'continuation'
def table(d,name):
 with (d/(name+'.tsv')).open(encoding='utf8')as file:return list(csv.DictReader(file,delimiter='\t'))
def get251(k,index):
 t=k+'-'+str(index);d=dest/t
 f=dest/(t+'.out')
 bill=json.loads((dest/(t+'.out.bill')).read_text())
 assert sha(f)==bill['sha'] and bill['code']==0
 final=json.loads(f.read_text().splitlines()[-1])
 base=(b0,b1)[index][k]
 seat=base['B'][1];rnd=int(base['B'][0])
 cas=table(d,'rounds');orders=table(d,'commands')
 selfrows=[r for r in cas if r['seat']==seat]
 assert [int(r['round']) for r in selfrows]==list(range(rnd,rnd+5))
 assert int((d/'steps.txt').read_text())==final['steps']
 opening=[(int(row["step"]),int(row["round"]),int(row["seat"]),int(row["kind"]),int(row['source']),int(row['target']),int(row['card'])) for row in orders[:len(base['C'])]]
 assert [line[:7] for line in base['C']]==opening,(k,index,next((a,b)for a,b in zip((line[:7] for line in base['C']),opening) if a!=b))
 combat=[r for r in table(d,'exchanges') if r['applied']=='1' and seat in (r['seat'],r['defender'])]
 harm=lambda r,toMe:int(r['actor_loss' if (r['seat']==seat)==toMe else 'victim_loss'])
 prev=(n0,n1)[index][k]
 note=dict(country=selfrows[0]['country'],steps=final['steps'],cash=[[int(r[n])for n in ('gold','industry','food')]for r in (selfrows[0],selfrows[-1])],
   force=[[int(r[n])for n in ('cities','ports','units','strength')]for r in (selfrows[0],selfrows[-1])],
   orders=[len(prev['C']),len(base['C'])-len(prev['C']),len(orders),sum(r['seat']==seat for r in orders)],
   review=[len(base['R']),sum(r[4]for r in base['R'])],
   mission=[[int(r[n])for n in ('mission','sector','target','issued')]for r in selfrows[1:]],
   combat=[sum(r['seat']==seat for r in combat),sum(r['seat']!=seat for r in combat),sum(harm(r,True)for r in combat),sum(harm(r,False)for r in combat)],
   direct=sorted(set(r['defender'] if r['seat']==seat else r['seat'] for r in combat),key=int),
   arrival=Counter(tuple([int(q) for q in l.split()[1:]][i] for i in [1,-2,-1]) for l in f.read_text().splitlines() if l.startswith("Q ")),
   timing=[bill['ns'],bill['peak']])
 return note,orders,cas

# A tagged cut must represent the actual original continuation. Exclude
# evaluation calls that did not lead to any commitment from the pair count.
cases=json.loads((x/'cases.json').read_text())
assert readout.keys()==cases.keys()
assert baseline.keys()==fixed.keys()=={t for t,d in readout.items() if d['Q']}
assert diff.keys()=={t for t in baseline if baseline[t]!=fixed[t]}
for k,d in readout.items():
 assert len(d['R'])==1 and 0<=d['R'][0][4]<=96 and d['R'][0][2]==int(d['B'][1])
 assert all(q[6]!=q[7] and q[2]==int(d['B'][1]) for q in d['Q'])
assert sha(x/'light1.full')==sha(x/'light2.full')
for k in baseline:
 assert baseline[k]['B']==fixed[k]['B']
 assert baseline[k]['R']==fixed[k]['R']
for k in diff:
 assert n0[k]['B']==n1[k]['B']==b0[k]['B']==b1[k]['B']
 cut=diff[k][0][0]
 for original,arm in ((baseline[k],n0[k]),(fixed[k],n1[k])):
  assert original['E'][4:]==arm['E'][4:]
  assert original['E'][0]==str(int(arm['E'][0])+cut-1)
  assert [r[1:]for r in original['C'] if r[0]>=cut]==[r[1:]for r in arm['C']]
  assert all(r[4]<=96 for r in arm['R'])
 assert all(0<=r[4]<=96 for b in [b0,b1]for r in b[k]['R'])
 old,new=n0[k]['C'][0],n1[k]['C'][0]
 assert old[1:7]!=new[1:7] and new[11]==1
 for bit in (0,1):
  saved=dest/(k+'-'+str(bit))/'initial.ew4save'
  assert sha(saved)==sha(x/'cuts'/(k+'_'+str(cut)+'.ew4save'))

checks=[d for d in readout.values()]
summary=dict(inputs=len(readout),shape=[sum(int(d['E'][j]) for d in checks) for j in range(4)],
             national=sum(d['R'][0][4]for d in checks),orders=sum(len(d['C'])for d in checks),
             delegated=sum(int(d['B'][2])for d in checks),active=len(baseline),
             hits=[[j,a,b,n]for (j,a,b),n in sorted(Counter(
                    (q[1],*q[-2:]) for row in checks for q in row['Q']).items())],
             unique=len({(t,q[3],q[4],q[5]) for t,qs in diff.items() for q in qs}),
             pairs=[])
for key in diff:
 q=diff[key]
 def post(b,n):
  return [r[1:7] for r in b[key]['C'][len(n[key]['C']):]]
 example=dict(round=int(n0[key]['B'][0]),tests=len(q),ticks=len({p[0]for p in q}),
              changed=post(b0,n0)!=post(b1,n1),random=b0[key]['E'][5:]!=b1[key]['E'][5:],
              first=[n0[key]['C'][0][3:12],n1[key]['C'][0][3:12]],
              quote=next(v[5:]for v in q if v[0]==q[0][0] and v[3]==n1[key]['C'][0][4]),arms=[])
 for i in range(2):
  r,_,_=get251(key,i)
  del r['arrival']
  example['arms'].append(r)
 summary['pairs'].append(example)
summary['artifacts']={p.name:sha(p) for p in [x/name for name in (
  'discovery.out','frozen.single','research.single','frozen.paired','research.paired','light0.full','light1.full','light2.full')]}
print(json.dumps(summary,ensure_ascii=False,indent=2))
