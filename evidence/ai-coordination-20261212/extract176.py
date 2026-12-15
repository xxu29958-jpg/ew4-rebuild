"""Read the paid search and execution arms, then export non-identifying outcomes."""
from pathlib import Path
import hashlib
import sys
import json
sys.path.insert(0,str(Path(__file__).resolve().parent))
from traces176 import (repo,loc,starts,combo,stock,distance,scope,control,money,travel,
                       plans,logged,touch,trial,same)
from bavaria176 import old,new,after,key

def snapshot(data):
    lead,orders,surge=data
    line=str(lead)
    for fields,units,departures in orders:
        line+="|"+",".join(map(str,fields))
        line+="".join("+"+str(i) for i in units)
        line+="".join("@"+str(i)+","+str(t) for i,t in departures)
    if surge:
        line+="!"+",".join(map(str,surge))
    return line


def identity():
    h="gbr-1135410633-01_r15_s14957"
    matched=0
    for row in (repo/"cross130-keys.tsv").read_text().splitlines():
        if row.startswith(h+"\t"):
            _,info,seat,i,role,stamp=row.split("\t")
            assert info==starts[h].summary[1] and seat==starts[h].brief[6]
            signature=snapshot(plans[h][int(i)][1])
            assert hashlib.sha256(signature.encode("ascii")).hexdigest()==stamp
            matched+=1
    assert matched==13


def focused():
    identity()
    formal=trial("activated",scope|control)
    assert all(same(z,combo[h]) for h,z in formal.items())
    catalogue={s["key"]:s for s in json.loads((repo/"frontier171.json").read_text())["inputs"]}
    def digest(z):
        return [*map(int,z.brief[14:20]),z.stats["excluded"],
                sorted(int(c[1]) for c in z.candidates if c[18] in z.eligible)]
    positions=[]
    for h,z in combo.items():
        a=starts[h]
        assert z.brief[21:26]==a.brief[21:26]
        assert (h==key)==(z.chosen!=a.chosen)==(z.brief[26:28]!=a.brief[26:28])
        extra=None
        if z.route[0] and z.eligible-a.eligible:
            extra=z.brief[1][:12]
            t=catalogue[extra]
            assert t["common"]==t["old"]==int(a.brief[19])
            for i in t["rows"]:
                events=[int(e[8]) for e in z.events if e[:2]==["E","4"]
                        and int(e[2])==i["slot"] and int(e[3])<int(z.brief[18])]
                assert events==i["y"][:int(z.brief[18])]
        positions.append(dict(id=ordinal[h],country=z.meta[10],turn=int(z.brief[5]),
                          control=h in control,tree=not z.route[0],prior=digest(a),stock=digest(money.get(h,a)),
                          radius=digest(travel.get(h,a)),both=digest(z),archive=extra))
    return positions


def action():
    assert old["A"]==new["A"] and old["B"]==new["B"] and old["L"]==new["L"]
    assert after[0]["A"]==after[1]["A"] and after[0]["N"]==after[1]["N"]
    for z,p in zip([old,new],after):
        assert p["I"][0].rng==z["F"][0].rng
        assert p["F"][0].why=="player"
    assert after[0]["E"][0].rng==after[1]["E"][0].rng
    assert after[1]["E"][0].same_orders and not after[1]["E"][0].equal
    return dict(requests=[g["D"][0][2:10] for g in [old,new]],
                funds=[r[2:] for r in new["B"]],orders=[r[2:7] for r in new["A"]],
                post=list(after[1]["F"][0][1:-1]),state=list(after[1]["E"][0][1:5]))


ordinal={h:i for i,h in enumerate(starts)}
data=dict(observed=len(touch),logged=[[ordinal[k],*r]for k,*r in logged],
          cases=focused(),execution=action())
with (loc/"public/guards176.json").open("x",encoding="utf8",newline="\n") as f:
    print(json.dumps(data,separators=(",",":")),file=f)
