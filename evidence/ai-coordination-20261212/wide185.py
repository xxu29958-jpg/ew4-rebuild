"""Collect missing width-eight pairs only. Read one previously measured country from a different ledger."""
from pathlib import Path
import sys,subprocess
here,origin,root=map(Path,sys.argv[1:4])
sys.path.insert(0,str(here))
from start145 import sha
from narrow177 import samples
source=(here/"budget125.cpp").read_text(encoding="utf8")
touched="gbr-1135410633-01_r15_s14957"
def build():
    a=source.index('            // Cover every width')
    b=source.index('            keys.push_back(mask);',a)
    with (root/"wide185.cpp").open('x',encoding='utf8',newline='\n')as f:
        f.write(source[:a]+"            if (n != 8) continue;\n"+source[b:])
def run(label,asset=None):
    paths=[p for p in samples(here,origin/'inputs.txt')if touched not in p.as_posix()]
    assert len(paths)==10
    exe=root/(label+".exe")
    data=root/(label+".tsv")
    receipt=root/(label+".ok")
    if asset and not data.exists():
        with data.open("xb") as f,(root/(label+".log")).open("xb")as e:
            subprocess.run([exe,asset,*paths],stdout=f,stderr=e,timeout=420,check=True)
        with receipt.open("x")as f:print(sha(data),sha(exe),sha(root/"wide185.cpp"),file=f)
    assert receipt.read_text().split()==[sha(data),sha(exe),sha(root/"wide185.cpp")]
    return data
if __name__=="__main__":
    if len(sys.argv)==4:build()
    else:
        for v in ("oldwide","newwide"):
            print(v,sha(run(v,sys.argv[4])),flush=True)
