"""Use the two transfer75 probes and alternate entire blocks, with no new play."""
from pathlib import Path
import sys,hashlib,subprocess,random,collections,csv,json,math,statistics
q,assets,features=map(Path,sys.argv[1:])
def sha(file):
    return hashlib.sha256(file.read_bytes()).hexdigest()
def table(rows):
    return ''.join('\t'.join(x)+'\n'for x in rows).encode('utf8')
def inputs_ok():
    for k,h,path in rows:
        if sha(Path(path))!=h: raise ValueError('input identity changed')
def data(path):
    return [line.split('\t')for line in path.read_text(encoding='utf8').splitlines()]
def by(path):
    return list(csv.DictReader(path.open(encoding='utf8'),delimiter='\t'))
def quantile(a,f):
    v=sorted(a)
    x=(len(a)-1)*f
    return v[int(x)]+(x-int(x))*(v[math.ceil(x)]-v[int(x)])
def stats(a):
    return dict(n=len(a),mean=statistics.fmean(a),median=statistics.median(a),p95=quantile(a,.95),maximum=max(a))
def delta(a,b):
    return dict(before=stats(a),after=stats(b),ratio=statistics.fmean(b)/statistics.fmean(a),
                paired_median=statistics.median(y/x for x,y in zip(a,b)if x>0))
rows=data(q/'inputs.txt')
if len(rows)!=439 or len({r[1]for r in rows})!=439:raise ValueError('439 distinct input identities required')
inputs_ok()
rng=random.Random(143)
rng.shuffle(rows)
sides='before','after'
result=dict(executable={name:sha(q/(name+'.exe'))for name in (*sides,'partial')},batch=[],features=sha(features))
log=q/'blocks'
log.mkdir()
master={k:[] for k in sides}
peaks=collections.defaultdict(list)
for i in range(20):
    tasks=rows[i*len(rows)//20:(i+1)*len(rows)//20]
    params=table(tasks)
    for side in (sides if i%2==0 else sides[::-1]):
        path=log/f'{side}{i}.tsv'
        cmd=[q/f'{side}.exe',assets]
        with path.open('xb')as out:
            r=subprocess.run(cmd,input=params,stdout=out,stderr=subprocess.PIPE,timeout=360)
        (log/f'{side}{i}.txt').write_bytes(r.stderr)
        r.check_returncode()
        lines=r.stderr.decode().splitlines()
        if len(lines)!=1 or not lines[0].startswith('peak\t'):raise RuntimeError('trace warning')
        peaks[side].append(int(lines[0].split('\t')[1]))
        buf=by(path)
        if [(x['key'],x['input'])for x in buf]!=[tuple(t[:2])for t in tasks]:raise ValueError('probe inputs')
        master[side]+=buf
    changed=collections.Counter(k for a,b in zip(master['before'][-len(tasks):],master['after'][-len(tasks):],strict=True)
                                for k in a if k!='ns' and a[k]!=b[k])
    if changed:raise ValueError(('diff',i,changed))
    durations=[sum(int(x['ns'])for x in master[side][-len(tasks):])for side in sides]
    result['batch'].append([len(tasks),*durations])
    print(i,len(tasks),*durations,flush=True)
inputs_ok()
for side in sides:
    items=master[side]
    with (q/(side+'.tsv')).open('x',encoding='utf8',newline='')as out:
        w=csv.DictWriter(out,fieldnames=list(items[0]),delimiter='\t',lineterminator='\n')
        w.writeheader()
        w.writerows(items)
    body=b''.join(('\t'.join(r[k]for k in r if k!='ns')+'\n').encode()for r in items)
    digest=hashlib.sha256(body).hexdigest()
    if result.setdefault('outcomes',digest)!=digest:raise RuntimeError('identity changed')
result['peak']={k:max(p)for k,p in peaks.items()}
result['sums']={k:sum(int(r[k])for r in items) for k in ('candidates','nodes','screen','deepen','final')}
result['commands']=collections.Counter(r['applied']for r in items)
result['draws']=sum(int(r['draws'])>0 for r in items)
for name,fn in [('all',lambda r:True),('joint',lambda r:int(r['candidates'])>0),('other',lambda r:not int(r['candidates']))]:
    result[name]=delta(*[[int(r['ns'])for r in master[side] if fn(r)]for side in sides])
with (q/'game.json').open('x',encoding='utf8')as out:
    json.dump(result,out,indent=1)
bench=q/'times.tsv'
with bench.open('xb')as out:
    subprocess.run([q/'partial.exe',features],check=True,stdout=out,timeout=180)
raw=by(bench)
result['isolated']={}
for j,t in enumerate(('urgency','subfront','withdrawal')):
    runs=[r for r in raw if int(r['path'])==j]
    assert len(runs)==10 and len({r['checksum']for r in runs})==1
    result['isolated'][t]=delta(*[[int(r[col])/int(r['n'])for r in runs]for col in ('full_ns','subset_ns')])
with(q/'public/cost143.json').open('x',encoding='utf8',newline='\n')as file:json.dump(result,file,indent=2,sort_keys=True)
print(result['sums'],result['commands'],result['peak'],result['all'])
