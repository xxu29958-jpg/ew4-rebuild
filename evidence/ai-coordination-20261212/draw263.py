"""Fixed input draw. Select on origin metadata alone before collecting responses."""
from pathlib import Path
from hashlib import sha256
import sys
import csv
import json
if not __debug__:raise RuntimeError('enable assertions')


def sample(pool):
    def digest(p):
        return sha256(p.read_bytes()).hexdigest()
    assert digest(pool/'inventory.list')=='bc67e34d3c89569523520afd0e2b0dba208f8a41e4a21185992fcf8b4da89554'
    assert digest(pool/'inventory.tsv')=='53a8152cd0fdfccc8da86cbc2d3eca47ed760e7e1c93d1511588a3e4f26d8ce4'
    srcs={v[0]:(v[1],Path(v[2]))for v in (line.split(' ',2) for line in (pool/'inventory.list').read_text('utf8').splitlines())}
    with (pool/'inventory.tsv').open(encoding='utf8')as f:
        data=[v for v in csv.DictReader(f,delimiter='\t')if v['skipped']==v['app']==v['link']=='0']
    assert len(data)==393
    out={}
    rank=lambda v:sha256(('263/alternative/'+v['hash']).encode()).hexdigest()
    for group,(low,high) in enumerate(((1,1),(2,20),(21,70),(71,999))):
        actors=set()
        for v in sorted(data,key=rank):
            if not low<=int(v['round'])<=high or v['seat']in actors:continue
            i=len(actors)
            actors.add(v['seat'])
            h,p=srcs[v['key']]
            assert h==v['hash']==digest(p)
            key=f'{group}-{i}'
            out[key]=dict(tier=group,check=i>=2,round=int(v['round']),actor=int(v['seat']),source=h,path=str(p))
            if len(actors)==6:break
        assert len(actors)==6
    assert len({v["source"]for v in out.values()})==24
    return out


if __name__=="__main__":
    print(json.dumps(sample(Path(sys.argv[1])),sort_keys=True,indent=1))
