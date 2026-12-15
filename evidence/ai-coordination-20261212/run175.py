"""Stage one British input only. Keep each completed variant immutable."""
from pathlib import Path
import subprocess,sys,hashlib
if not __debug__:
    raise RuntimeError("enable checks")
loc,q,assets=map(Path,sys.argv[1:4])
arms={"base":("prior","current"),"study":("stock","range","joint"),"continuation":("panel",)}[sys.argv[4]]
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
k="gbr-1135410633-01_r15_s14957"
x,= [l.split("\t") for l in (q/"inputs.txt").read_text(encoding="utf8").splitlines() if l.startswith(k+"\t")]
source=Path(x[2])
assert sha(source)==x[1]=="c18ac784fe35f7a1986d321e5c8e672ca3105069901065f34f286ea51073c298"
for label in arms:
    exe=loc/(label+'.exe')
    target=loc/(label+'.tsv')
    with target.open('xb') as f:
        subprocess.run([exe,assets,source],stdout=f,timeout=180,check=True)
    with (loc/(label+'.ok')).open('x') as f:
        print(sha(target),sha(exe),x[1],file=f)
    print(label,sha(target),target.stat().st_size)
