"""Compose the station check from pre-existing state identities only."""
import hashlib,json,sys
from pathlib import Path
if not __debug__:raise RuntimeError("assertions required")
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
import draw263
from audit259 import sha,rows


def cases(plan):
    root=plan/'sites261'
    fixed={v['source'] for v in draw263.sample(root).values()}
    source={v[0]:(v[1],v[2])for v in (line.split(' ',2)for line in (root/'inventory.list').read_text('utf8').splitlines())}
    out={}
    for v in rows(root,'inventory'):
        if v['skipped']!='0' or v['hash']in fixed:continue
        key=v['key']
        h,p=source[key]
        assert h==v['hash']==sha(Path(p))
        rank=hashlib.sha256(('station264:'+h).encode()).hexdigest()
        out[key]=dict(source=h,path=p,rank=rank,hold=rank[0]>='4',seat=int(v['seat']),cycle=int(v['round']))
    assert len(out)==442==len({v['source']for v in out.values()})
    return dict(sorted(out.items(),key=lambda item:item[1]['rank']))


if __name__=='__main__':
    print(json.dumps(cases(Path(sys.argv[1])),sort_keys=True,indent=1))
