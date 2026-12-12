import csv,sys,collections
from pathlib import Path
root=Path(sys.argv[1])
def rows(name):
 with (root/(name+'.tsv')).open(encoding='utf-8-sig',newline='') as f:
  for row in csv.DictReader(f,delimiter='\t'):
   if None not in row.values() and row['round'].isdecimal():yield row
windows=[(1,100),(331,430)]
R={(int(r['round']),r['seat']):r for r in rows('rounds') if int(r['round'])<=431}
S={(int(r['round']),r['seat']):r for r in rows('theater-metrics') if int(r['round'])<=431}
assert len(R)==len(S)==431*32
events=collections.defaultdict(collections.Counter)
for row in rows('commands'):
 t=int(row['round'])
 if t>430:break
 for i,j in windows:
  if i<=t<=j:
   k=row['kind']
   rec=events[i,row['seat']]
   rec['attacks']+=k in ['3','10','attack','steady_attack']
   rec['moves']+=k in ['1','move']
   rec['cards']+=k in ['4','card']
   rec['total']+=1
dest=Path(sys.argv[2])
with dest.open('x',newline='',encoding='utf8') as f:
 w=csv.writer(f,delimiter='\t')
 w.writerow('first last seat country defeated wars gold industry food cities units ships strength delta_strength kills created zero_force_rounds isolated_unit_rounds target_changes different_targets attacks moves cards total'.split())
 for a,b in windows:
  for sid in range(32):
   s=str(sid);l=R[a,s];r=R[b+1,s];m=S[b+1,s];e=events[a,s];ts=range(a,b+1)
   targets=[R[t,s]['target'] for t in ts]
   w.writerow([a,b,s,l['country'],r['defeated'],m['active_wars'],*[r[k] for k in 'gold industry food cities units ships strength'.split()],int(r['strength'])-int(l['strength']),int(r['kills'])-int(l['kills']),sum(int(R[t+1,s]['units_created']) for t in ts),sum(R[t,s]['units']=='0' for t in ts),sum(int(S[t,s]['isolated_units']) for t in ts),sum(x!=y for x,y in zip(targets,targets[1:])),len(set(targets)-{'-1'}),*[e[k] for k in 'attacks moves cards total'.split()]])
  town=[r for r in rows('cities') if a<=int(r['round'])<=b]
  print(a,b,'transitions',len(town),'distinct',len(set(r['tile'] for r in town)))
for a,b in windows:
 data=[r for r in csv.DictReader(dest.open(),delimiter='\t') if r['first']==str(a)]
 print(a,b,{k:sum(int(r[k]) for r in data) for k in 'attacks moves cards kills created'.split()})
 print('surviving no attacks',[r['country'] for r in data if r['defeated']=='0' and r['attacks']=='0'])
 print('no forces throughout with cities',[r['country'] for r in data if r['cities']!='0' and r['zero_force_rounds']=='100'])
 print('industry cap',sum(r['industry']=='9999' for r in data if r['defeated']=='0'))
