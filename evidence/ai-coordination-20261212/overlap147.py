"""Cross-tabulate changes relative to the same 96-node decisions, not just their totals."""
import sys
import json
from pathlib import Path
from collections import Counter
sys.path.insert(0,str(Path(__file__).resolve().parent))
from run145 import collect


def compare(before,after,field):
    a,b,c=after
    patterns,overlap=Counter(),Counter()
    for k,p in before.items():
        left,middle,right=[field(v[k])for v in (a,b,c)]
        code="".join(str(int(v!=field(p)))for v in (left,middle,right))
        patterns[code]+=1
        if code[0]==code[2]=="1":
            overlap["both_same" if left==right else "both_different"]+=1
        elif code[0]=="1":overlap["only_natural"]+=1
        elif code[2]=="1":overlap["only_fixed"]+=1
        else:overlap["neither"]+=1
    assert sum(patterns.values())==sum(overlap.values())==len(before)
    return dict(breakdown=overlap,three_arms=patterns)


def summarize(q):
    _,arms=collect(q)
    control=arms[96][0]
    return {b:dict(plan=compare(control,x,lambda z:z.chosen),
                   front=compare(control,x,lambda z:z.meta[12:15]),
                   command=compare(control,x,lambda z:z.brief[21]))
            for b,x in arms.items()if b!=96}


if __name__=="__main__":
    values=summarize(Path(sys.argv[1]))
    with Path(sys.argv[2]).open("x",encoding="utf-8",newline="\n")as f:
        json.dump(values,f,sort_keys=True,indent=2)
        f.write("\n")
