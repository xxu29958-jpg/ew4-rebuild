"""Reconstruct the prediction comparison from isolated evidence folders."""
from collections import Counter
import csv,hashlib,json,re,statistics,sys
from pathlib import Path
if not __debug__:raise RuntimeError("assertions required")


def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


import csv
def cases(rc):
 out={}
 for idx in (10,11,12):
    d,=[d for d in (rc/'natural').glob(f'g{idx:04d}*') if d.is_dir()]
    f=d/'initial.ew4save'
    with (d/'experiment.tsv').open('rt',encoding='utf8') as fp:
        item=next(csv.DictReader(fp,delimiter='\t'))
    digest=sha(f)
    assert item['seat']==str((idx-10)%3) and item['seed']==item['advisor_seed']
    assert json.loads(d.with_suffix('.json').read_text('utf8'))['initial.ew4save']==digest
    out['early'+str(idx)]=[f,int(item['advisor_seed']),digest]
 for cycle in [121,220,700]:
    f=rc/'absent'/'moments'/(str(cycle)+'.ew4save')
    out['late'+str(cycle)]=[f,2044275508,sha(f)]
 return out


def coverage(root):
    gc=json.loads((root/'gcov.json').read_text('utf8'))
    table=gc['files']['algorithms/bayesian.hpp']
    text=(root/'source/src/algorithms/bayesian.hpp').read_text('utf8').splitlines()
    def hit(marker):
        return sum(t for i,j,k,n,t in table['functions'] if marker in text[i-1])
    return dict(inputs=hit('standardize('),dot=hit('dot_design('),products=hit('quadratic_form_chol('),
                mean=hit('predict_mean('),identity=sha(root/'gcov.json'))


def charged(p):
    q=json.loads(p.with_suffix(p.suffix+'.bill').read_text('utf8'))
    o=p.with_suffix(p.suffix+'.stderr')
    assert q['code']==0 and q['sha']==sha(p) and q['stderr']==o.stat().st_size
    return q|dict(err=sha(o))


def scan(text):
    roots=[]
    calls=Counter()
    size=seen=0
    for row in text.decode('utf8').splitlines():
        k,*t=row.split()
        calls[k]+=1
        if k in 'UFW':
            assert len(k)==1 and len(t)==26+(5 if k=='F'else 2)
            assert all(re.fullmatch('[0-9a-f]{8}',u)for u in t)
        elif k=='P':
            assert size==seen
            head=list(map(int,t))
            seat,cycle,cap,paid,basis,winner,size,ref=head[:8]
            scores=head[8:32]
            assert cap==96 and 0<=paid<=cap and (0<=winner<size or winner==-1)
            assert len(scores)==24 and len(head)==33+head[32]
            if basis==2:
                assert winner==scores[3] and scores[1]==head[32] and winner in head[33:]
            seen=0
            roots.append([cap,paid,size,basis,winner])
        else:
            assert k=='C' and 0<=seen<size
            seen+=1
    assert size==seen
    return dict(calls=dict(calls),nodes=sum(v[1]for v in roots),roots=roots)


def rows(p):
    with p.open(encoding='utf8',newline='')as f:return list(csv.DictReader(f,delimiter='\t'))


def pair(x,label,stamp):
    v,w=x/'whole',x/'asked'
    s1,s2=[v/(label+'.out'),w/(label+'.out')]
    bills=[charged(s)for s in (s1,s2)]
    log1,log2=[q.with_suffix('.out.stderr').read_bytes() for q in (s1,s2)]
    assert log1==log2 and s1.read_bytes()==s2.read_bytes()
    item=scan(log1)|dict(bills=bills)
    if label=='seat':
        trace=s1.read_bytes()
        assert trace==(x.parent/'full265/reference').read_bytes()==(x/'tracked').read_bytes()
        return item|dict(actions=trace.count(b'\n$ '),steps=trace.count(b'\n~ ')+trace.count(b'\n! '))
    left,right=v/label,w/label
    files={p.name for p in left.iterdir()}
    assert len(files)==17 and files=={p.name for p in right.iterdir()}
    table={}
    skip={'timing.tsv':{'elapsed_ms','planning_p95_us','settle_p95_us'},'country-turns.tsv':{'elapsed_us'}}
    for key in sorted(files):
        p,q=left/key,right/key
        if key in skip:
            a,b=rows(p),rows(q)
            assert a and b and len(a)==len(b) and skip[key]<=a[0].keys()
            def norm(body):return [[(k,v)for k,v in row.items()if k not in skip[key]]for row in body]
            assert norm(a)==norm(b)
            table[key]=hashlib.sha256(json.dumps(norm(a)).encode()).hexdigest()
        else:
            assert p.read_bytes()==q.read_bytes()
            table[key]=sha(p)
    assert table['initial.ew4save']==stamp
    header,=rows(left/'experiment.tsv')
    assert header['player_policy']==header['enemy_policy']=='enhanced' and header['tuning']=='standard'
    assert header['domination']==header['steady']=='1'
    return item|dict(actions=len(rows(left/'commands.tsv')),steps=json.loads(s1.read_bytes())['steps'],files=table,
                     seat=int(header['seat']),turns=len(rows(left/'country-turns.tsv')))


def bench(x):
    text=(x/'bench.log').read_text('ascii').splitlines()
    sizes=list(map(int,text[0].split()[1:]))
    data=[list(map(int,l.split())) for l in text[1:]]
    assert len(data)==26 and [v[:2]for v in data[:2]]==[[-1,0],[-1,1]]
    for j in range(12):
        a,b=data[2+2*j:4+2*j]
        assert a[:2]==[j,j%2] and b[:2]==[j,1-j%2]
        assert a[2:4]==b[2:4] and a[3]==4 and a[5]==b[5]==data[0][5]*4==data[1][5]*4
    return dict(sizes=sizes,data=data,bill=charged(x/'bench.log'))


def summary(data):
    rows=data['bench']['data'][2:]
    old,new=([v[4]/v[3]/1.e6 for v in rows if v[1]==mode]for mode in (0,1))
    paired=[1.-n/o for o,n in zip(old,new,strict=True)]
    totals=Counter()
    for k,q in data['cases'].items():
        totals.update(q['calls'])
        for label in ['actions','steps','nodes','turns']:totals[label]+=q.get(label,0)
    f,u,w=(totals[k]for k in 'FUW')
    return dict(counts=dict(totals),whole=5*(f+u+w),selected=4*f+2*u+w,products=4*f+u+w,
                before_ms=statistics.median(old),after_ms=statistics.median(new),
                saving=[min(paired),statistics.median(paired),max(paired)])


def run(x):
    fixed=json.loads((x/'sample.json').read_text('utf8'))
    assert sha(x/'sample.json')=='7f5c047aaa8f23a4ee48e69499e6079f4ae3daebfafc4f97da4d25383d885e94'
    cert=cases(x.parent/'rc246')
    assert fixed=={k:[v[1],v[2],1]for k,v in cert.items()}
    used={t.split()[1]for t in (x.parent/'full265/inputs').read_text().splitlines()}
    assert len(used)==45 and not used.intersection(v[1] for v in fixed.values())
    result={'source':'b209a3d826e14a3fec9fda8712ddff93ed631b30','sample':sha(x/'sample.json'),
            'bench':bench(x),'coverage':[coverage(root)for root in [x.parent/'full265',x]],
            'proof':charged(x/'tracked'),'check':json.loads((x/'cross1.log').read_text('utf8')),
            'cases':{k:pair(x,k,v[1])for k,v in ({'seat':[0,None]}|fixed).items()},
            'binaries':{mode:{k:sha(x/mode/k)for k in ['world.exe','deliver.exe']}for mode in ['whole','asked']}}
    result['total']=summary(result)
    return result


if __name__=='__main__':
    result=run(Path(sys.argv[1]).resolve())
    f=Path(__file__).resolve().parent/'heads266.json'
    with f.open('x',encoding='utf8',newline='\n') as fp:
        json.dump(result,fp,ensure_ascii=False,sort_keys=True,indent=1)
        fp.write('\n')
    print(sha(f),result['total'],result['coverage'])
