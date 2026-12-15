from pathlib import Path
from collections import defaultdict, Counter
import sys,json,hashlib
q,previous=map(Path,sys.argv[1:3])
def check(actual,expected):
    if actual != expected:
        raise ValueError((str(actual)[:180],str(expected)[:180]))
def load(name):
    pool={}
    for line in (q/(name+'.raw')).read_text('utf8').splitlines():
        kind,*data=line.split('\t')
        if kind=='BEG':
            key=data[0]
            assert key not in pool
            pool[key]=bag=defaultdict(list)
        bag[kind].append(data)
        bag['all'].append((kind,data))
    return pool
def state(bag):
    t,=bag['T']
    return dict(method=t[5], info=t[1], seat=int(t[2]), cost=list(map(int,t[6:12])),
                R=[[int(v) if j not in (1,15) else v for j,v in enumerate(s)]for s in bag['R']],
                E=[list(map(int,r)) for r in bag['E']],
                P=[list(map(int,r)) for r in bag['P']],
                V=[list(map(int,v+x))for v,x in zip(bag["V"],bag["X"],strict=True)])
def decisions(bag):
    return [x.split(',') for x in bag['T'][0][12:]]
sets={name:load(name)for name in ('play','roots','historical','effect')}
p=json.loads((previous/"roots208.json").read_text(encoding='utf8'))['0']

def survey(bag):
    counts=Counter()
    paid=[]
    prev=0
    for tag,r in bag["all"]:
        if tag=="PAY":
            assert r[2]=="1"
            paid.append([r[0],int(r[1]),[],0])
        if tag=="EXACT":counts["exact"]+=1
        if tag=="HIT":paid[-1][3]+=1
        if tag=="MISS":
            sid,d,h,n,v,b,y,num_virtual,seen,serial=map(int,r)
            assert 0<=b<=v<=y<=n and 0<=num_virtual<=n
            assert serial==prev
            prev+=1
            kind=("empty" if not n else "subset" if n==b else "union" if n==v
                  else "other_group" if n==y else "partial" if y else "new")
            counts[kind]+=1
            counts["records"]+=1
            paid[-1][2].append(kind)
            if n and v and n>v: counts["overlap"]+=1
    for letter,step,miss,hits in paid:
        counts["payment"]+=1
        counts["with_witness" if hits else "all_failed"]+=1
        if hits and miss: counts["partial_failure_with_witness"]+=1
        if not hits:
            if not miss: counts['no_new_key']+=1
            elif set(miss)<={'subset','union'}:counts['upper']+=1
            elif set(miss)=={'empty'}:counts['empty_only']+=1
    assert len(bag['ROOT'])==1
    check(len(bag['T']),1)
    state1=state(bag)
    assert state1["cost"][0]<=96
    check(sum(z[4]-z[3] for z in state1["E"]), state1['cost'][0])
    counts.update(choices=1,legal=len(decisions(bag)),nodes=state1['cost'][0])
    return counts

check(set(sets["play"]),set(p))
for k,z in sets['play'].items():
    for key,val in state(z).items():
        check(val,p[k][key])
report={}
for name in ('play','roots','historical'):
    report[name]=sum((survey(b) for b in sets[name].values()),Counter())
    print(name,dict(report[name]))
assert sum(b['upper'] for b in report.values())==3
# Every actually observed non-empty full cover in these reference traces
# has a single, previously exhaustive superset. Only two input decisions.
report['sensitivity']=[]
for name,index in [('roots','2'),('historical','151'),('play','2412')]:
    first,last=sets[name][index],sets["effect"][index]
    x,y=state(first),state(last)
    check(x["info"],y["info"])
    check(x['P'],y['P'])
    check([[r[0],r[1],r[2],r[6],r[7],r[8],r[9],r[10]] for r in x["E"]],
          [[r[0],r[1],r[2],r[6],r[7],r[8],r[9],r[10]] for r in y["E"]][:len(x["E"])])
    check([r[:4]+r[7:] for r in x["V"]],[r[:4]+r[7:] for r in y["V"]][:len(x["V"])])
    check([r[:2]+r[3:] for r in decisions(first)],[r[:2]+r[3:] for r in decisions(last)])
    if name!='historical':check([r[:4]+r[5:] for r in x['R']],[r[:4]+r[5:] for r in y['R']])
    if name=='play':check(first['all'],last['all'])
    suffix=y['E'][len(x['E']):]
    if name=='historical':check([(s[2],s[3],s[4],s[8])for s in suffix],[(27,94,96,0)])
    else:check(suffix,[])
    report['sensitivity'].append(dict(input=[name,index],info=x['info'],before=x['cost'],after=y['cost'],
        subset=[list(map(int,v))for v in last["SUBSET"]],prefix=len(x['E']),
        pay_delta=len(last["PAY"])-len(first["PAY"]),extra=suffix))
if len(sys.argv)>3:
    with Path(sys.argv[3]).open("x",encoding="utf8",newline="\n")as f:
        json.dump(report,f,sort_keys=True,ensure_ascii=False,indent=2)
        f.write('\n')
