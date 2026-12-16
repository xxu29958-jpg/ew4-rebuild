"""Normalize the private focused captures. Never emit save names or binary data."""
from pathlib import Path
import sys,json
def rows(tag,stem='audit'):
 raw=b/f"{stem}-{tag}-focus.raw"
 groups={}
 for line in raw.read_text("utf8").splitlines():
  t,*r=line.split('\t')
  if t=="BEG":
   k=r[0];groups[k]=[]
  else:groups[k].append(line)
 return groups
def part(L,name):
 return [s.split('\t')[1:]for s in L if s.startswith(name+'\t')]
def parse(L):
 t,=part(L,'T')
 c=[x.split(',')for x in t[12:]]
 return t,c,next(r[0]for r in c if r[-1]=='1')

def normalized(lines,audit):
    t,c,who=parse(lines)
    assert t[5]=='staged_shared_panel_ply4'
    paid=int(t[6])
    before=0
    trials=[]
    hits=[]
    if audit:
        checks=0
        for line in lines:
            if line.startswith("AUDIT\t"):checks+=1
            if line.startswith("USED\t"):
                hits.append(checks)
                checks=0
        assert not checks and len(hits)==len(part(lines,'E'))
        assert part(lines,'USED')==[e[:5]for e in part(lines,'E')]
    for i,raw in enumerate(part(lines,'E')):
        phase,j,d,left,right,cap,reused,val,ok,alias,terminal=map(int,raw)
        assert left==before and left<=right<=cap<=96
        accessed=hits[i]if audit else 0
        trials.append([phase,j,d,right-left,reused,val,ok,alias,terminal,accessed])
        before=right
    assert paid==before
    return dict(paid=paid,screen=int(t[7]),deep=int(t[8]),finals=int(t[11]),draws=int(t[10]),
                candidates=[[int(s[0]),s[1],*map(int,s[2:])] for s in c],choice=int(who),
                events=trials,panels=[list(map(int,e))for e in part(lines,'P')])

def join(q,root):
    global b
    b=root/'probe'
    cases=[]
    identities={}
    for tag in ['play','roots','historical']:
        stats=json.loads((q/'focused'/(tag+'.json')).read_text('utf8'))
        base=json.loads((q/(tag+'.json')).read_bytes())
        for k,actual in rows(tag,'verified').items():
            old=base[k]
            a=parse(old)[0]
            t=parse(actual)[0]
            assert a[:6]==t[:6] and a[7:9]==t[7:9] and a[11]==t[11]
            assert [v[:4]+v[-1:]for v in part(old,'R')]==[v[:4]+v[-1:]for v in part(actual,'R')]
            v=dict(group=tag,index=int(k),info=identities.setdefault(t[1],len(identities)),control=k in stats["controls"],
                   before=normalized(old,False),after=normalized(actual,True))
            cases.append(v)
    return cases
if __name__=="__main__":
    if not __debug__:raise RuntimeError("assertions required")
    q,root,out=map(Path,sys.argv[1:4])
    data=join(q,root)
    with out.open("x",encoding="utf8",newline="\n")as f:
        for x in data:
            f.write(json.dumps(x,separators=(',',':'))+"\n")
