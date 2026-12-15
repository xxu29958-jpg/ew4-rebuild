"""Check the five portfolio arms and independently match all nine older complete columns."""
from pathlib import Path
from collections import Counter
import json
if not __debug__:
    raise RuntimeError("enable checks")
root=Path(__file__).resolve().parent

def british():
    data=json.loads((root/"pressure175.json").read_text())
    assert len(data["pairs"])==507
    assert not any(t[-1]!=7 or t[0]>96 for t in data["full"])
    seen=set()
    flips=[set() for i in range(6)]
    totals=[Counter() for i in range(6)]
    lost=[set() for i in range(6)]
    small=[Counter() for i in range(6)]
    for mask,*runs in data["pairs"]:
        assert mask not in seen and 0<mask<4096 and len(runs)==12
        seen.add(mask)
        width=mask.bit_count()
        assert width in (7,8)
        domain=(mask&255)|((mask&~255)<<1)
        for j in range(6):
            a,b=runs[j*2:j*2+2]
            for turn,extra in [(a,0),(b,256)]:
                cost,deep,last,rounds,excluded,choice=turn
                assert 0<=excluded<=cost<=96 and 0<=choice<13
                assert not (deep|last|1<<choice)&~(domain|extra)
            win=b[-1]==8
            if width==7:
                small[j].update(dict(pairs=1,u=int(win),flip=int(a[-1]!=b[-1] and not win)))
                continue
            if a[-1]!=b[-1] and not win:
                flips[j].add(mask)
            if b[3]<a[3]:
                lost[j].add(mask)
            totals[j].update(dict(pairs=1,paid=a[0]+b[0],off=a[3],on=b[3],
                                  u=int(win),late=int(bool(a[2]&~b[2])),early=int(bool(a[1]&~b[1])),
                                  excluded=b[4]))
        if width==8:
            assert runs[10][3]>=runs[4][3] and runs[11][3]>=runs[5][3]
            if mask in lost[5]:
                assert runs[10][2]==runs[11][2] and runs[10][-1]==runs[11][-1]
    assert [len(x) for x in flips]==[28,33,0,0,0,0] and flips[0]<=flips[1]
    assert [len(x) for x in lost]==[36,36,265,420,414,5]
    assert not (lost[5]&lost[2]) and lost[5]=={3375,3389,3437,3501,3885}
    assert totals[5]["paid"]==85940 and totals[5]["on"]==985 and totals[2]["on"]==520
    assert totals[5]["excluded"]==125 and totals[2]["excluded"]==9635
    for j in range(6):
        assert small[j]["pairs"]==12 and totals[j]["pairs"]==495
        print(j,len(flips[j]),len(lost[j]),dict(totals[j]),dict(small[j]))

def natural():
    data=json.loads((root/"guards176.json").read_text())
    old={r["key"]:r for r in json.loads((root/"frontier171.json").read_text())["inputs"]}
    assert data["observed"]==90 and len(data["logged"])==487
    flags=Counter()
    scope=set()
    for i,seq,s,p,q,ok,r1,r2,used,cap,tree in data["logged"]:
        assert 0<=used<=cap<=96 and 0<=r1<=2 and 0<=r2<=2 and ok==(p>=q//2)
        flags[ok,bool(r1 and r2),used==cap]+=1
        if not ok or r1 and r2:
            scope.add(i)
    assert flags=={(0,False,False):264,(0,False,True):1,(1,True,False):4,(1,False,False):218}
    assert len(data["cases"])==49 and len(scope)==40
    tally=Counter()
    for row in data["cases"]:
        a=row["prior"]
        b=row["both"]
        assert row["control"]==(row["id"] not in scope)
        if row["control"]:
            assert a==b
            continue
        for label in ["prior","stock","radius","both"]:
            vals=row[label]
            assert vals[0]==sum(vals[1:4])<=96 and vals[1]==a[1]
            for j in (0,4,6):
                tally[label,j]+=vals[j]
        assert not set(a[7])-set(b[7])
        if row["archive"]:
            f=old[row["archive"]]
            assert set(b[7])=={x["slot"] for x in f["rows"]}
            assert f["old"]==f["common"]==a[5]==b[5] and f["known"]>=a[4]
            tally["extra"]+=1
        if b[4]<a[4]:
            assert row["archive"]
            tally["less"]+=1
        tally["more"]+=b[4]>a[4]
        if b[5]!=a[5]:
            assert row["country"]=="bav" and row["turn"]==2 and a[5]==2 and b[5]==0
            tally["change"]+=1
    assert [tally[n] for n in ("extra","less","more","change")]==[9,8,3,1]
    assert [[tally[label,n] for n in (0,4,6)] for label in ["prior","stock","radius","both"]]==[
        [3439,86,42],[3293,81,93],[3435,86,42],[3289,81,93]]
    r=data["execution"]
    assert [x[-2:] for x in r["requests"]]==[[71,33],[74,40]]
    assert r["state"]==[0,1,1,1] and r["post"][:5]==["player",3,2,19,140]
    assert len(r["orders"])==4 and all(t[-1] for t in r["orders"])
    print("natural",tally)


if __name__=="__main__":
    british()
    natural()
