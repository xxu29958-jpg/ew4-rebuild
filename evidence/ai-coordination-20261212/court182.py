"""Check the current diagnostic consumer and actual first command on matched saves."""
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from tally182 import *
import json,subprocess
picked=sorted(k for (k,i),ok in pairs.items()if ok)
cases=picked+sorted(controls)
inputs={r[0]:r for r in table(origin/'inputs.txt')}

def record(tag,names,refs):
    exe=root/(tag+'.exe')
    folder=root/tag
    output=folder/'brief.tsv'
    stamp=folder/'stamp'
    if asset and not folder.exists():
        folder.mkdir()
        feed=''.join('\t'.join(inputs[k])+'\n'for k in names).encode()
        command=[exe,asset]
        if tag!='off':command.append(folder)
        with output.open('xb')as f,(folder/'err').open('xb')as err:
            subprocess.run(command,input=feed,stdout=f,stderr=err,check=True,timeout=120)
        with stamp.open('x')as f:print(sha(exe),sha(output),file=f)
    assert stamp.read_text().split()==[sha(exe),sha(output)]
    rows=table(output)[1:]
    assert [r[0] for r in rows]==names
    forecasts={}
    for r in rows:
        key=r[0]
        assert r[:28]==refs[key][:28],(key,[i for i in range(28)if r[i]!=refs[key][i]])
        assert r[1]==sha(Path(inputs[key][2]))
        if tag!='off':
            forecasts[key]=table(folder/key/'joint-forecasts.tsv')[1:]
    return forecasts

before=record('before',cases,{k:prior_arm[k].brief for k in cases})
after=record('after',cases,{k:updated[k].brief for k in cases})
off={r[0]:r for r in table(prior/'direct/off.tsv')[1:]}
record('off',list(off),off)
views=[]
for k in cases:
    old_rows,new_rows=before[k],after[k]
    ally=[r for r in old_rows if r[4]=='3']
    if k in controls:
        assert old_rows==new_rows
    else:
        assert new_rows==[r for r in old_rows if r[4]!='3']
        assert all(r[5]=='hold_line' and int(r[6]) and r[9] for r in ally)
    views.append([updated[k].brief[1],int(k in controls),int(updated[k].brief[5]),int(updated[k].brief[6]),
                  int(updated[k].brief[19]),len(old_rows),len(new_rows),[r[5:] for r in ally]])
print("consumer",len(cases),len(off),Counter((v[1],v[5]-v[6])for v in views))
ledgers=[]
for k in sorted(b.keys()|late.keys()):
    z=updated[k]
    ledger=[i for i in range(len(z.candidates))if(k,i)in pairs]
    ledgers.append([z.brief[1],int(k in b),len(z.candidates),len(z.events),int(z.brief[14]),int(z.brief[19]),ledger])
report=dict(records=ledgers,consumers=views,off=len(off),totals=dict(total))
receipt=root/'public'/'zero182.json'
if receipt.exists():
    assert json.loads(receipt.read_bytes())==report
else:
    with receipt.open('x')as f:
        json.dump(report,f,separators=(',',':'))
        f.write('\n')
