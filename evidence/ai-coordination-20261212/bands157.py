"""Separate mean/tail truncation and mixing from transmission to other plans."""
from collections import Counter
from fractions import Fraction as Q
from pathlib import Path
from statistics import median
import json
import sys
from panels157 import fixtures, saved, score


def parts(row,outcomes):
    n=len(outcomes)
    mean=Q(sum(outcomes),n)
    tail=Q(sum(sorted(outcomes)[i//4] for i in range(n)),n)
    w=row[1]
    return (1-w)*mean+w*tail,(1-w)*int(mean)+w*int(tail)


def analyze(values):
    counters={}
    for k,winner,offer in values:
        n=len(offer[winner][4])
        for i,row in offer.items():
            top=offer[winner][0]
            if row[0]==top:
                continue
            c=counters.setdefault(n,Counter())
            c["alternatives"]+=1
            c["gap_sum"]+=top-row[0]
            y=row[4]
            scale=8*n
            initial,prior=parts(row,y)
            for j in range(n):
                c["trials"]+=1
                x=y[:j]+(y[j]+8,)+y[j+1:]
                continuous,packed=parts(row,x)
                actual=score(row,x)
                assert continuous>initial and packed>=prior and actual>=row[0]
                c["zero_components"]+=packed==prior
                c["rounded_away"]+=actual==row[0] and packed!=prior
                c["positive_below"]+=row[0]<actual<top
                c["match"]+=actual==top
                c["strict"]+=actual>top
                # Equal mean increment with the same concentration on one draw.
                c["same_mean_strict"]+=score(row,y[:j]+(y[j]+scale,)+y[j+1:])>top
                c["all_plus8_strict"]+=score(row,tuple(v+8 for v in y))>top
    for n,c in counters.items():
        assert c["trials"]==sum(c[k]for k in ("zero_components","rounded_away","positive_below","match","strict"))
    return {n:dict(c)for n,c in sorted(counters.items())}


if __name__=="__main__":
    if not __debug__:
        raise RuntimeError("checks required")
    work, control, fixed, contracts, relay = map(Path,sys.argv[1:6])
    cases=dict(saved(control,fixed,contracts,relay))
    if len(sys.argv)>6:
        cases["supplied"]=fixtures(Path(sys.argv[6]))
    with (work/"bands.json").open("x",encoding="utf8",newline="\n")as f:
        json.dump({k:analyze(v) for k,v in cases.items()},f,separators=(",",":"))
        f.write("\n")
