from pathlib import Path
import sys,csv
q=Path(sys.argv[1])
def rows(name):return list(csv.DictReader((q/name).read_text().splitlines(),delimiter='\t'))
for x,y in zip(rows('before-on.tsv'),rows('now-on.tsv')):
 if x['cmd']==y['cmd']:continue
 for name,r in [('before',x),('after',y)]:
  kind,seat,s,t,c,offer,instant=r['cmd'].split(',')
  assert kind in ['1','4'] and r['key']==x['key']==y['key'] and r['ok']=='1'
  print(r['key'],name,seat,c,s,t)
