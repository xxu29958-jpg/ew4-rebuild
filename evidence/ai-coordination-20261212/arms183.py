"""Single-position controls, never run the player. Pass the asset directory only to collect new evidence."""
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent))
from sax183 import table,sha,observe,subprocess

def collect(root, origin, prior, base, assets=None):
    actual,trace=observe(root,origin,prior,base)
    k,h,path=next(r for r in table(origin/"inputs.txt") if r[0]==actual[0][1])
    ref=next(r for r in table(base/"96/trace.tsv") if r[0]==k)
    feed="\t".join([k,h,ref[4],ref[26],ref[27],path])+"\n"
    homes={}
    files=[]
    for t in (5073,5508,5075):
        folder=root/str(t)
        tape=folder/"home.tsv"
        exe=root/"arm.exe"
        err=folder/"conditional.tsv"
        if assets and not folder.exists():
            folder.mkdir()
            with tape.open("xb")as f,err.open("xb")as log:
                subprocess.run([exe,assets,folder,str(t)],input=feed.encode(),stdout=f,stderr=log,timeout=90,check=True)
            with (folder/"stamp").open("x")as f:print(sha(exe),sha(tape),sha(err),file=f)
        assert (folder/"stamp").read_text().split()==[sha(exe),sha(tape),sha(err)]
        rows=list(table(tape))
        assert rows[-1][0]=='F' and rows[-1][3:7]==['advanced','24','1','0'] and rows[-1][8]=='0'
        change=next(i for i,r in enumerate(rows) if r[0]=='P'and r[2]=='3')
        assert rows[:change]==actual[:change]
        assert rows[change][20:22]==['5075',str(t)]
        if t==5073:assert rows==actual
        state=rows[-1][-2]
        file=folder/(state+'.ew4save')
        assert sha(file)==state
        files.append('\t'.join([k,str(t),'23','1','136','5509',state,str(file)])+'\n')
        homes[t]=rows
    folder=root/"later"
    out=folder/"windows.tsv"
    exe=root/"next.exe"
    if assets and not folder.exists():
        folder.mkdir()
        with out.open("xb")as f,(folder/"err").open("xb")as log:
            subprocess.run([exe,assets],input=''.join(files).encode(),stdout=f,stderr=log,timeout=180,check=True)
        with (folder/"stamp").open("x")as f:print(sha(exe),sha(out),file=f)
    assert (folder/"stamp").read_text().split()==[sha(exe),sha(out)]
    windows={t:[r for r in table(out)if int(r[2])==t] for t in homes}
    return trace,list(table(root/"5073/conditional.tsv")), homes,windows

if __name__=="__main__":
    trace,local,homes,windows=collect(*map(Path,sys.argv[1:]))
    print(*local,sep='\n')
    for t,rows in homes.items():
        print(t,[(r[3],r[4],r[5],r[8])for r in rows if r[0]=='A'],windows[t][-1][4:-1])
