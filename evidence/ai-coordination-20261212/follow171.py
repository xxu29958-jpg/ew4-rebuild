"""Use one conditional handoff only. Reuse both original alternative arms when present."""
import subprocess
if not __debug__:
    raise RuntimeError("enable checks")
from pathlib import Path
from collections import Counter,defaultdict
import sys, json
report=Path(sys.argv.pop(1)).resolve()
sys.path[:0]=[str(report),str(report.parents[1]/'tools')]
from state147 import read,sha,types,text,layout
from start145 import table
b,q,earlier,prior,folder,assets,out=map(Path,sys.argv[1:])
old=read(earlier,b)[0]
updates=read(q/'follow',q/'follow')[0]
all_inputs={k:(h,path) for k,h,path in table(b/"inputs.txt")}
inputs=[c for c in json.loads((folder/"public/frontier171.json").read_bytes())['inputs'] if c['old']!=c['price']]
by_id={h[:12]:k for k,(h,path) in all_inputs.items()}
assert len(by_id)==len(all_inputs)
trace={r[0]:r for r in table(folder/'three/96/trace.tsv')[1:]}

from results152 import affected,command,reply
from window164 import schedule, responses
variants=read(prior/"follow",prior/"follow")[0]
assert len(inputs)==2
winners=[c for c in inputs if c["common"]==c["price"]]
sole,=winners
k0=by_id[sole["key"]]
assert variants[k0]["J"][0].digest==trace[k0][27]
mismatch,=[c for c in inputs if c["common"]!=c["price"]]
k=by_id[mismatch["key"]]
key=trace[k]
z=updates[k]
assert z["N"][0].choice==mismatch['old']
assert z["J"][0].digest!=key[27]
assert key[1]==z["I"][0].source and int(key[19])==mismatch["price"]
contract=None
for r in table(folder/"three/96/detail.tsv"):
    if r[0]=="I":
        focus=r[1]==k
    elif focus and r[0]=="R" and r[1]==key[19]:
        assert not contract and r[3:5]==['1','0']
        contract=r[18]
assert contract
dest=folder/'witness'
save=dest/'states'
receipt=dest/'events.tsv'
h,path=all_inputs[k]
assert sha(Path(path))==h
if not receipt.exists():
    save.mkdir(parents=True)
    data="\t".join([k,h,key[4],str(z["N"][0].info),key[19],contract,path])+"\n"
    with receipt.open('xb') as f:
        subprocess.run([folder/"witness.exe",assets,save],input=data.encode(),stdout=f,
                       timeout=180,check=True)
    with (dest/"verified").open('x') as f:
        print(sha(receipt),sha(folder/"witness.exe"),h,key[27],file=f)
assert (dest/"verified").read_text().split()==[sha(receipt),sha(folder/"witness.exe"),h,key[27]]
assert sha(Path(path))==h
x=defaultdict(list)
for tag,name,n,*vals in table(receipt):
    assert name==k
    x[tag].append(types[tag](name,int(n),*(t if f in text else int(t) for f,t
        in zip(layout[tag].split(),vals,strict=True))))
assert x['I']==z['I'] and x["N"][0].nodes==0 and x["N"][0].choice==int(key[19])
assert [x["H"][0].digest,x["J"][0].digest]==key[26:28]
assert [x["H"][0].rng,x["J"][0].rng]==key[24:26]
assert x["F"][0].first==key[27] and sha(save/(x["F"][0].digest+".ew4save"))==x["F"][0].digest
assert all(all(t.ok for t in y["A"]) and y["F"][0].rejected==0 for y in (z,x))
from results152 import packet,keep,layout as reply_layout
previous=None
for i,(rows,states) in enumerate(schedule(b,q,earlier)):
    if rows[0][0]!=k:
        continue
    assert previous is None and states[1]==z
    previous=responses(q,i,rows)[1]
    old_request=rows[1]
assert previous
# Use the actual successor binary from the earlier arm, without repeating it.
# Initial/terminal per-board comparison flags involve other experiments.
# Never merge them. Compare actual records and settlement digests only.
request=(k,int(key[19]),*old_request[2:6],x["F"][0].digest,
         save/(x["F"][0].digest+".ew4save"))
target=dest/"next.tsv"
app=q/"window.exe"
verified=dest/"next.sha256"
if not target.exists():
    data="\t".join(map(str,request))+"\n"
    with target.open("xb") as f:
        subprocess.run([app,assets],input=data.encode(),stdout=f,timeout=480,check=True)
    with verified.open("x") as f:
        print(sha(target),sha(app),request[-2],file=f)
assert verified.read_text().split()==[sha(target),sha(app),request[-2]]
other=defaultdict(list)
for tag,name,slot,tick,*vals in table(target):
    assert name==k and slot==key[19]
    other[tag].append(packet[tag](int(tick),*(t if f in keep else int(t) for f,t
        in zip(reply_layout[tag].split(),vals,strict=True))))
owner=z['I'][0].seat
common=set(map(command,z['A']))&set(map(command,x['A']))
brief=[]
for nation,post in [(z,previous),(x,other)]:
    first,=post['I']
    end,=post["F"]
    assert first.rng==nation["F"][0].rng and end.why=="player"
    assert end.count==len(post['A']) and end.episodes==len(post['B']) and end.reviews==len(post['N'])
    assert end.paid==sum(n.nodes for n in post['N']) and all(0<=n.nodes<=96 for n in post['N'])
    assert all(n.seat!=owner for n in post["B"])
    assert all(a.ok for a in nation["A"])
    brief.append(dict(slot=nation["N"][0].choice,lead=[nation["N"][0].front,nation["N"][0].mission,nation["N"][0].target],
                      other=[list(t[2:5]) for t in nation["D"] if t.sector==5],
                      ordered=[t.uid for t in nation["R"] if t.sector==5],
                      assignments=[[t.uid,t.target,t.tile,t.progress] for t in nation["Y"] if t.sector==5],
                      actions=len(nation["A"]),
                      changed=[[*command(t),t.opponent,t.own_loss,t.other_loss] for t in nation['A']
                               if command(t) not in common],
                      costs=[sum(getattr(t,f) for t in nation["A"]) for f in
                             "own_loss other_loss side area gold ind food".split()],
                      end=list(end[1:-1]),duels=[r for t in post["A"] if (r:=reply(owner,t))]))
summary=dict(seat=owner,turn=z['N'][0].round,
             plans=affected(previous,other,"N",lambda t:(t.turn,t.front,t.mission,t.target)),
             actions=affected(previous,other,"A",lambda t:(t.turn,command(t))),
             at_handoff=z["F"][0].rng==x["F"][0].rng,
             at_player=previous["E"][0].rng==other["E"][0].rng,
             same_result=previous["F"][0].digest==other["F"][0].digest,
             slots=brief)
print(summary)
with out.open('x',encoding='utf8',newline='\n') as f:
    json.dump(summary,f,separators=(",",":"))
    f.write("\n")
