"""Build a static, self-contained owner view from the checked ledger."""
from pathlib import Path
import json,sys
folder=Path(__file__).resolve().parent
data=json.loads((folder/"sax183.json").read_bytes())
routes=("5073","5508","5075")
result={"views":{},"reply":[],"totals":{r:[]for r in routes}}
result["local"]=[[r[i] for i in (2,3,6,8,10,11)]for r in sorted(data["local"],key=lambda z:-int(z[11]))]
for route in routes:
    rows=data["home"][route]
    window=data["windows"][route]
    moves=[]
    for r in rows:
        if r[:2]==["P","3"]and r[19]==r[20]:
            moves.append(f"{r[9]} 号在 {r[19]} 等待。没有发出移动命令。")
        if r[0]=="A":
            moves.append(f"{r[7]} 号从 {r[3]} 移至 {r[4]}。" if r[2]=="1"else f"花费 {r[19]} 在 {r[3]} 招募 {r[11]} 号。")
    cells={r[2]:r[3:] for r in window if r[0]=="Z"}
    result["views"][route]=dict(distance=next(r[1]for r in result["local"]if r[0]==route),
        guard=cells["5509"][3]+" HP",claim=int(cells["5073"][0]),wallet=window[-1][-4:-1],moves=moves)
for world,label in [("attack","出手"),("idle","等候")]:
    for r in data[world]:
        if r[0]!="Q":continue
        result["reply"].append([label,*r[1:]])
        if r[1]in routes:result["totals"][r[1]].append(int(r[5]))
template=(folder/"sax183.html.in").read_text(encoding="utf8")
assert template.count("__DECISIONS__")==1
with Path(sys.argv[1]).open("x",encoding="utf8",newline="\n")as f:
    f.write(template.replace("__DECISIONS__",json.dumps(result,ensure_ascii=False,separators=(',',':'))))
