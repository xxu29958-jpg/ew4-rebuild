"""Compare removal of each paid projection. Do not resample unpaired adaptive trees."""
from pathlib import Path
import sys,json
from collections import Counter
from fractions import Fraction as F
base=Path(__file__).resolve().parent
if not __debug__:raise RuntimeError("enable checks")
if len(sys.argv)>1:
    sys.path.insert(0,str(Path(sys.argv[1]) / "tools"))
else:
    sys.path.insert(0,str(base.parents[1] / "tools"))
from strategy_lab.continuation import Estimate, WorldSet, Objective
from strategy_lab.coupling import oracle_range,oracle_gap

def valuation(values,w,adjust=0,recorded=None):
    shared=WorldSet('audit','observer','shared',tuple(range(len(values))))
    return Estimate.evaluate(shared,Objective(w,adjust),enumerate(values),recorded=recorded)

def compare(name,panels,shift):
    c=Counter()
    samples={}
    cache={}
    for case,budget,winner,rows in panels:
        n=len(rows[0][-1])
        assert all(len(r[-1])==n for r in rows)and 0<budget<=96
        assert len({r[0]for r in rows})==len(rows)
        assert any(r[0]==winner and r[4]==max(t[4]for t in rows)for r in rows)
        w,={F(r[2])for r in rows}
        same=len({r[3]for r in rows})==1
        original={}
        columns={}
        owner=None
        errors=0
        official={}
        for i,g,_,adjust,score,values in rows:
            v=valuation(values,w,adjust,score)
            assert original.setdefault(g,values)==values
            other=valuation([x+adjust for x in values],w)
            assert v.raw+adjust==other.raw
            errors+=v.score!=other.score
            if winner==i:owner=g
            add=adjust if shift else 0
            columns[g]=max(columns.get(g,[x+add for x in values]),[x+add for x in values])
            official[g]=max(official.get(g,score),score)
        assert owner in columns and len(columns)>=2
        c.update(decisions=1,nodes=budget,offers=len(rows),groups=len(columns),
                 common_adjustment=same,translated=errors,worlds=n,aliases=len(rows)-len(columns))
        if name=="original":assert len(columns)<=3
        if name=="fair":assert n==6 and all(v%24==0 for y in columns.values()for v in y)
        def optimum(v):
            return max(valuation(y,w).score for y in v)
        def perfect(v):
            return valuation(list(map(max,zip(*v))),w).score
        any_change,any_wrong,any_blind=False,False,False
        for g,seq in columns.items():
            kept=[y for k,y in columns.items()if k!=g]
            left=[seq]
            known=oracle_gap(kept,left,w)
            signature=(tuple(sorted(tuple(sorted(col)) for col in kept)),tuple(sorted(seq)),w)
            # Values alone do not identify equivalent projection requests.
            # A small memo stores only scalar endpoints, never a reordered witness.
            r=oracle_range(kept,left,w)
            assert r.minimum.loss.continuous<=known.continuous<=r.maximum.loss.continuous
            assert r.integer_min.outer<=known.integer<=r.integer_max.outer
            for x in (r.minimum,r.maximum,r.integer_min.witness,r.integer_max.witness):
                assert all(sorted(a)==sorted(b)for a,b in zip(x.kept+x.withdrawn,kept+left,strict=True))
                assert oracle_gap(x.kept,x.withdrawn,w)==x.loss
            blind=official[owner]-max(y for k,y in official.items()if k!=g)
            before=optimum(kept+left)
            after=optimum(kept)
            fixed=before-after
            info_full=perfect(kept+left)-before
            info_after=perfect(kept)-after
            assert min(info_full,info_after)>=0 and known.integer-fixed==info_full-info_after
            if not shift and same:assert fixed==blind
            if shift and not errors:assert fixed==blind
            rlo,rhi=r.minimum.loss.continuous,r.maximum.loss.continuous
            qlo,qhi=r.integer_min.outer,r.integer_max.outer
            values=(rlo,rhi,qlo,qhi)
            assert cache.setdefault(signature,values)==values
            amb=rlo!=rhi
            wrong=not qlo<=fixed<=qhi
            variance=known.integer!=fixed
            any_change|=amb
            any_wrong|=wrong
            any_blind|=variance
            c.update(variable=amb,integer_variable=qlo!=qhi,interior=rlo<known.continuous<rhi,
                     integer_exact=r.integer_min.exact and r.integer_max.exact,off_range=wrong,
                     fail=not rlo<=known.continuous<=rhi,nonzero=known.integer>0,
                     missing=known.integer==0<qhi,perfect_more=known.integer>fixed,
                     perfect_less=known.integer<fixed,full_lost=blind>0,positive=rlo>0,
                     integer_positive=qlo>0,conditional_mismatch=not same and fixed!=blind)
            def remember(tag,condition):
                if condition:
                    item=(case,budget,winner,g,seq,kept,str(w),str(rlo),str(known.continuous),str(rhi),
                          qlo,known.integer,qhi,fixed,blind)
                    samples.setdefault(tag,item)
            remember("variable",amb and qlo!=qhi)
            remember("conflict",wrong)
            remember("interior",rlo<known.continuous<rhi and qlo<known.integer<qhi)
            remember("inverse",known.integer<fixed)
            remember("failed",not r.integer_min.exact or not r.integer_max.exact)
        c.update(has_variation=any_change,not_oracle=any_wrong,has_difference=any_blind)
    return dict(c),samples
data=json.loads((base/'paid190.json').read_bytes())
def check():
    assert list(data)==["original","dispatch","fair"]
    expected={
        # Choices, paid, proposals, distinct projections, complete draws, continuous variation,
        # integer variation, mismatched advance loss, perfect-information larger/smaller.
        ("original",False):(293,21524,773,772,1955,356,347,12,22,0),
        ("original",True):(293,21524,773,772,1955,353,344,17,24,1),
        ("dispatch",False):(7,577,15,15,31,10,10,2,2,0),
        ("fair",False):(96,6411,432,432,576,330,330,43,85,62),
    }
    for (name,shift),answer in expected.items():
        c,s=compare(name,data[name],shift)
        assert not c["fail"] and c["integer_exact"]==c["groups"] and not c["translated"]
        keys="decisions nodes offers groups worlds variable integer_variable off_range perfect_more perfect_less"
        assert tuple(c[k]for k in keys.split())==answer
        if name=="original" and shift:
            case=s["inverse"]
            assert case[:4]==(305,88,9,2) and case[10:]==(19,22,22,23,23)
        print(name,"shift" if shift else "raw",answer)

if __name__=="__main__":
    check()
