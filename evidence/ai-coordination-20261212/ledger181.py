"""Check both native bindings against actual command sectors and public trace fields."""
if not __debug__:
    raise RuntimeError('assertions required')
from pathlib import Path
from collections import Counter,defaultdict
import json,sys,hashlib
q,here=map(Path,sys.argv[1:])
sys.path.insert(0,str(here))
from start145 import table,sha
from run145 import load
old=json.loads((q/'cards.json').read_bytes())
obs=json.loads((q/'selection.json').read_bytes())
def extract(folder):
    base=folder/'96'
    ref={r[0]:r for r in table(base/'trace.tsv')[1:]}
    values=load(folder,'96',list(ref),ref,96,0)
    assert sha(base/'detail.tsv.actors')==(base/'actor-digest').read_text()
    marked=table(base/'detail.tsv.actors')
    shifts=defaultdict(dict)
    memo={}
    lines=defaultdict(list)
    for k,e,op,*info in marked:
        v=values[k]
        if op=='B':i=int(info[0])
        else:
            event=v.events[int(e)]
            assert event[0]=='E',(k,e,op,event)
            i=int(event[2])
        key=k,i
        lines[key].append((int(e),op,*info))
        if op=='D':
            a,b,u,t,hp,eta,lead,land,remain,ground=map(int,info)
            assert a!=b
            group=shifts[key]
            assert group.setdefault(u,(a,b,t,hp,lead,land))==(a,b,t,hp,lead,land)
        if op=='B':
            assert info[1]==v.candidates[i][15]
            memo[key]=(info[1],*map(int,info[2:]))
    for k,v in values.items():
        assert (v.summary[3],v.directives)==(old[k][1],old[k][3]),k
        if folder==q:assert v.candidates==old[k][2] and v.brief[19]==old[k][0],k
    return values,shifts,memo,lines
values,shifts,memo,lines=extract(q)
links=set()
live=set()
for key,item in shifts.items():
    k,i=key
    for u,(a,b,t,hp,one,two) in item.items():
        if u in (one,two):
            links.add((k,i,a,b,u));live.add(key)
expected={(k,i,a,b,u)for k,x in obs.items()for i,a,b,u,*_ in x}
assert links==expected
bad=defaultdict(list)
for (k,i),rows in lines.items():
    key=k,i
    for e,op,*x in rows:
        if op not in ('H','R','C','B'):continue
        uid=int(x[1]if op in ('H','R') else x[2])
        second=shifts[key].get(uid)
        if not second:continue
        bad[op].append((k,i,e,old[k][0]==str(i),second,x))

after, debit, new, post = extract(q/'rebound')
assert list(after) == list(values) and {key:item for key,item in debit.items() if item} == {
    key:item for key,item in shifts.items() if item}
rosters=defaultdict(list)
for k,seat,src,uid,tile,power,mobile,land,mov in table(q/'rosters.tsv'):
    rosters[k,int(src)].append((int(uid),int(tile),int(power),int(mobile),int(land)))

assert memo.keys()==new.keys() and lines.keys()==post.keys()
observations=Counter()
changes=[]
public=[]
counts=Counter()
for k,z in values.items():
    n=after[k]
    assert z.events==n.events and z.meta==n.meta and z.summary==n.summary and z.pool==n.pool
    assert z.brief[:20]==n.brief[:20] and z.brief[21:28]==n.brief[21:28]
    for a,b in zip(z.candidates,n.candidates,strict=True):
        assert a[:15]==b[:15] and a[16:]==b[16:]
    counts['events']+=len(z.events)
    counts['candidates']+=len(z.candidates)
    counts['paid']+=int(z.brief[14])
    fingerprint=hashlib.sha256(repr((z.events,z.brief[:20],z.brief[21:28],z.directives,
                                     [r[:15]+r[16:]for r in z.candidates])).encode()).hexdigest()
    public.append([z.brief[1],int(k in obs),len(z.candidates),len(z.events),int(z.brief[14]),
                   int(z.brief[19]),int(z.brief[20]!=n.brief[20]),fingerprint])
for p,rows in post.items():
    k,i=p
    def fixed(records):
        return [r for r in records if r[1] in ('R','C','D')]
    assert fixed(rows)==fixed(lines[p])
    for ev,tag,*x in rows:
        observations[tag]+=1
        if tag=='A':
            src,u,a,v,b,*_=map(int,x)
            one,two=(max(((n,uid,loc)for uid,loc,n,*flags in rosters[k,src]
                          if n>0 and flags[j] and uid not in shifts[p]),key=lambda item:item[0],
                         default=(0,0,-1))for j in (0,1))
            assert (u,a,v,b)==(*one[1:],*two[1:])
        if tag in ('H','B','R','C'):
            uid=int(x[1] if tag in ('R','H') else x[2])
            assert uid not in shifts[p]
        if tag=='Y':latest=x
        if tag=='H' and int(x[1]) and int(x[3])==0:
            assert int(latest[1])>0 and int(latest[2])==0
            counts["zero_after_reply"]+=1
    old_row, new_row=memo[p],new[p]
    if old_row==new_row:continue
    kind,actor,loc,to,eta,home,score,mitigation=old_row
    a,b,t,*_=shifts[p][actor]
    assert kind=="hold_line" and a==home and b!=a and t==loc==to and new_row[5:]==old_row[5:]
    assert new_row[0]==('hold_line' if new_row[1] else 'no_available_unit')
    left=sorted(id for id,info in shifts[p].items() if info[0]==home)
    choices=[[id,site,hp]for id,site,hp,mobile,_ in rosters[k,a] if id not in left and mobile and hp>0]
    expected=max(choices,key=lambda t:t[-1],default=(0,-1,0))
    assert new_row[1:4]==(expected[0],expected[1],expected[1])
    changes.append([values[k].brief[1],i,home,b,score,actor,t,left,choices,new_row[1],new_row[2]])
assert not bad['R'] and not bad['C'] and len(bad['B'])==len(changes)
report=dict(arms=public,changes=changes,assignments=len(links),affected_candidates=len(live),
            pre_hold=len(bad['H']),events=dict(observations),totals=dict(counts),
            normal=json.loads((q/'meter.json').read_bytes()))
print(dict(counts),dict(observations),len(changes))
record=q/'public'/'actors181.json'
if record.exists():
    assert json.loads(record.read_bytes())==report
else:
    with record.open('x')as f:json.dump(report,f,separators=(',',':'));f.write('\n')
