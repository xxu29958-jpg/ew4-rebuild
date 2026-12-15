"""Only test internally capped, unfinished panels from an existing run."""
from pathlib import Path
import csv,sys
here,repo,bundle,root=map(Path, sys.argv[1:5])
sys.path.insert(0,str(here))
from make145 import edit
source=repo/"src"
def save(f,s):
    if len(sys.argv)>5:
        assert (root/f).read_text(encoding='utf8')==s
        return
    with (root/f).open("x",encoding="utf8",newline="\n")as z:z.write(s)
import json
body=(here/"budget125.cpp").read_text(encoding="utf8")
data=json.loads((here/"wide185.json").read_bytes())
table={(k,m,t):entry for k,m,t,base,entry in data['rows']}
sample=set()
all_failed=set()
for (k,m,t),entry in table.items():
    if not m or not entry[4]:continue
    all_failed.add((k,m,t))
    if t==11 and entry[-1] not in (8,table[k,m,10][-1]):sample.add((k,m,t))
for group in sorted({(k,t)for k,m,t in all_failed}):
    cases=[key for key in all_failed if (key[0],key[2])==group]
    for value in sorted({table[key][4] for key in cases}):
        subset=[key for key in cases if table[key][4]==value]
        sample.add(min(subset))
        sample.add(max(subset))
if root.name=="shared":
    # Same underlying calculation, different commitments. Only these
    # old contenders can reach the changed admission test (see 194).
    all_failed=set()
    sample={(k,m,t)for (k,m,t),r in table.items()
            if data['inputs'][k]=='gbr-4225648176-01_r12_s10251' and m and t==11
            and (r[1]>>5)&1 and (r[1]>>8)&1}
    assert len(sample)==330 and all(table[x][4]==0 for x in sample)
need={}
for k,m,t in sorted(all_failed if root.name=="all"else sample):
    need.setdefault(data['inputs'][k],set()).add(m*2+t-10)
body=edit(body,'#include "rules/theater_ismcts.cpp"','#include "rules/theater_ismcts.cpp"\n#include <set>')
sites=''.join('            {"'+k+'",{'+','.join(map(str,sorted(v)))+'}},\n'for k,v in need.items())
body=edit(body,'        std::vector<unsigned> keys;', '        const std::map<std::string,std::set<int>> attempts{\n'+sites+'        };\n        const auto& sites=attempts.at(key);\n        std::vector<unsigned> keys;')
body=edit(body,'keys.size() * 2','keys.size()')
body=edit(body,'keys[i/2], 10 + static_cast<int>(i % 2)','keys[i]/2, 10 + static_cast<int>(keys[i] % 2)')
body=edit(body,'            keys.push_back(mask);\n            for (int arm : {10, 11}) {','''            for (int arm : {10, 11}) {
                const auto tag=2*mask+static_cast<unsigned>(arm-10);
                if (!sites.contains(static_cast<int>(tag))) continue;
                keys.push_back(tag);''')
save("test.cpp",body)

print("requested",len(need),sum(map(len,need.values())))
if len(sys.argv)>5:
    import subprocess
    from narrow177 import samples
    from start145 import sha
    asset,origin=map(Path,sys.argv[5:7])
    paths=[p for p in samples(here,origin/'inputs.txt') if (p.parent.name if p.stem=='game'else p.stem)in need]
    assert len(paths)==len(need)
    with (root/"panel.tsv").open("xb")as f,(root/"err").open("xb")as e:
        subprocess.run([root/"panel.exe",asset,*paths],stdout=f,stderr=e,timeout=210,check=True)
    with (root/"panel.ok").open("x")as f:
        print(sha(root/"panel.tsv"),sha(root/"panel.exe"),file=f)
