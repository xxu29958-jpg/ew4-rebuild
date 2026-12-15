"""Check the sole newly selected commitment up to the next human decision."""
from pathlib import Path
import sys
import json
sys.path.insert(0,str(Path(__file__).resolve().parent))
from traces176 import assets,starts,combo,live,index,loc,sha
from run173 import recent,q
from run147 import run
from part164 import subset
from state147 import read
from window164 import play
from results152 import reduce, command, responses

key,=[h for h,z in combo.items() if starts[h].chosen!=z.chosen]
assert key=="cycle2step265"
start,change=starts[key],combo[key]
old=live[key]
assert old["N"][0].choice==int(start.brief[19])and old["J"][0].digest==start.brief[27]
root=loc/"joint"
follow=root/"follow"
if assets:
    if not (root/"inputs.txt").exists():
        with (root/"inputs.txt").open("x",encoding="utf8",newline="\n") as f:
            print(key,change.brief[1],index[key],sep="\t",file=f)
    if not follow.exists():
        subset(root,{key})
    if not (follow/"turns-0").exists():
        run(follow,assets,follow,loc/"country.exe")
new=read(follow,follow)[0][key]
bundles=[]
for g,home in [(old,(q/"follow" if key in recent else Path(sys.argv[10]))),(new,follow)]:
    check=g["F"][0]
    save=home/"states"/(check.digest+".ew4save")
    assert sha(save)==check.digest
    bundles.append((key,g["N"][0].choice,g["I"][0].seat,g["I"][0].round,100,8314,check.digest,save))
after=play(loc,assets,0,bundles) if assets else responses(loc,0,bundles)
if __name__=="__main__":
    for g,p in zip([old,new],after):
        print(g["N"][0].choice, len(g["A"]), g["D"][0][2:10], [x[2:] for x in g["B"]])
        print(p["F"][0][1:-1],p["E"][0][1:5])
    print("ledger",old["A"]==new["A"],after[0]["A"]==after[1]["A"],after[0]["N"]==after[1]["N"])
    print("stop", [p["F"][0].why for p in after])
