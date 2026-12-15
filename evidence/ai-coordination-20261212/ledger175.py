"""Produce a compact digest from version-identified budget125 records for a single British input."""
if not __debug__:
    raise RuntimeError("enable checks")
import sys,runpy,contextlib,io,json,hashlib
from pathlib import Path
base,loc,another=map(Path,sys.argv[1:4])
k="gbr-1135410633-01_r15_s14957"
with contextlib.redirect_stdout(io.StringIO()):
 ref=runpy.run_path(str(base/'verify-cross130.py'))
 a,b,c=ref["versions"]()
budget=ref["budget"]
def parse(side):
 path=loc/(side+'.tsv')
 bin=loc/(side+'.exe')
 assert (loc/(side+'.ok')).read_text().split()==[hashlib.sha256(x.read_bytes()).hexdigest() for x in (path,bin)]+[ref['inputs'][k]]
 arms={}
 for block in budget["groups"]([path]):
  key,info,front,arm=budget['measure'](block)
  assert key[0]==k
  arms[key]=arm
 return arms
prior=parse("prior")
now=parse("current")


loc=another
stock,reach,ab=map(parse,('stock','range','joint'))
cases=[m for v,m,u in prior if u==10]
assert len(cases)==507
versions=[c,prior,now,stock,reach,ab]
assert len(prior)==1015 and all(side.keys()==prior.keys() for side in versions[2:])

def selected(x):
    return [x.paid,x.stage2_ids,x.stage3_ids,x.completed4,x.discarded,x.winner]


def package():
    proof=[]
    for mask in sorted(cases):
        data=[selected(ver[k,mask,t]) for ver in versions for t in [10,11]]
        proof.append([mask,*data])
    orig=[selected(v[k,0,11]) for v in versions]
    return dict(full=orig,pairs=proof)


if __name__=="__main__":
    with Path(sys.argv[4]).open("x",encoding="ascii",newline="\n") as f:
        print(json.dumps(package(),separators=(",",":")),file=f)
