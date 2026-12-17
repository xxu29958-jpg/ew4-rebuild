"""Independently parse gcov text and check module entry counters from JSON."""
from collections import Counter
from pathlib import Path
import hashlib,json,re,subprocess,sys
if not __debug__:raise RuntimeError("assertions required")


def validate(base,gcov,ledger):
    root=(base/'source'/'src').resolve()
    counts=Counter()
    exceptions=[]
    wanted={(o,s,n):v for o,s,n,v in ledger['rejected']}
    positions={}
    expected=Counter()
    for path,(digest,_,version) in ledger['notes'].items():
        assert hashlib.sha256((base/path).read_bytes()).hexdigest()==digest
        doc=json.loads(subprocess.run([gcov,'-j','-t',path],cwd=base,capture_output=True,check=True).stdout)
        for f in doc['files']:
            p=Path(f['file'])
            if not p.is_relative_to(root):continue
            rel=p.relative_to(root).as_posix()
            positions.update({(path,rel,z['name']):z['start_line'] for z in f['functions']})
            expected.update((path,rel,z['name'],z['execution_count'])for z in f['functions'])
        result=subprocess.run([gcov,'-b','-t',path],cwd=base,capture_output=True,check=True)
        assert not result.stderr,result.stderr[:320]
        rel=None
        for raw in result.stdout.decode('utf8').splitlines():
            if ':Source:' in raw:
                p=Path(raw.partition(':Source:')[2])
                rel=p.relative_to(root).as_posix() if p.is_relative_to(root) else None
                continue
            if not rel:continue
            if raw.startswith('function '):
                count=int(raw.rsplit(' called ',1)[1].split(' ',1)[0])
                counts[path,rel,raw[9:].rsplit(' called ',1)[0],count]+=1
            elif wanted and rel=='persistence/game_save.cpp':
                parts=raw.split(':',2)
                if len(parts)==3 and parts[1].strip().isdigit():
                    key=(path,rel,int(parts[1]))
                    if key in wanted:
                        n=int(parts[0].strip().rstrip('*'))
                        assert n>0 and n%(1<<32)==wanted.pop(key)%(1<<32)
                        exceptions.append([rel,key[2],n])
    assert not counts-expected
    missed=sorted([k,positions[p,k,n],t] for (p,k,n,t) in (expected-counts).elements())
    assert not wanted
    return dict(checked=counts.total(),missing=missed,files=len({k for _,k,_,_ in counts}),extra=exceptions)


if __name__=='__main__':
    base=Path(sys.argv[1]).resolve()
    print(json.dumps(validate(base,sys.argv[2],json.loads((base/'gcov.json').read_text('utf8')))))
