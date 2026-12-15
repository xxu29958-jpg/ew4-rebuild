"""Export only decision records, matched draws and the execution windows actually used."""
from run179 import *
import hashlib
import json

def mark(items):
    return hashlib.sha256(json.dumps(items,separators=(",",":")).encode()).hexdigest()


def release(path,content):
    with path.open('x',encoding='utf8',newline='\n') as f:
        print(json.dumps(content,separators=(",",":")),file=f)


def tree(path):
    result=[]
    current=None
    for r in table(path):
        if r[0]=='T':
            current=None
            if r[4]=="0":
                continue
            assert r[6]=="ismcts_ucb" and list(map(int,(r[9],r[11])))==[0,0]
            current=[r[1],*map(int,[r[2],r[3],r[4],r[5],r[7],r[8],r[10],r[12]]),list(offer(r)),[],[]]
            result.append(current)
        elif current:
            if r[:2]==['E','2']:
                assert r[7]=="0"
                current[-2].append(list(map(int,r[2:7]+r[8:10])))
            elif r[0]=="V":
                current[-1].append(list(map(int,r[1:])))
            else:
                assert r[:2]==['E','0']
    return result


def outcomes(g):
    assert g['I'][0].seat==1 and g['I'][0].round==15
    p=window[g['F'][0].digest]
    assert p['F'][0].turn==16 and p['F'][0].seat==1
    names={b.seat:b.name for b in p["B"]}
    assert names[5]=="ned"
    focus=[t[1:]for t in p["A"]if t.other==1 or t.dst==5057 or t.src==5057]
    return dict(main=g["N"][0][7:10],orders=[d[2:14]for d in g["D"]],
                reserves=[y[2:]for y in g["Y"]],home=[o[2:]for o in g["A"]],
                start=g["I"][0].rng,end=[g["F"][0].digest,g["F"][0].rng],respond=focus,
                next=p["F"][0][1:],leaders=[n[1:6]for n in p["N"]],
                responses=mark(p["A"]),names=names)


def final():
    distinct={}
    for label,g in data.items():
        slot=picked(heads[label])
        facts=outcomes(g)
        if slot in distinct:
            assert distinct[slot]==facts
        distinct[slot]=facts
    assert len(distinct)==len(window)
    return dict(masks=selected,by_plan=distinct)


if __name__=="__main__":
    release(out/"public"/"tree179.json",
            [tree(old/"active.tsv"),tree(new/"path.tsv")])
    release(out/"public"/"turns179.json",final())
