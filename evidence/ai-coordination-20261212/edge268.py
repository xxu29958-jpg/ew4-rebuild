"""Separate, post-review probes. Not part of the sealed cohort."""
from fractions import Fraction as Q
from itertools import product
from pathlib import Path
import sys
if not __debug__:raise RuntimeError("assertions required")
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here))
from check268 import Evidence,assess,direct


def run():
    def check(e,s,t,**options):
        return assess(e,s,t,complete=(True,True),**options)
    old=[(0,0),(1,1)]
    new=[(0,1)]
    e=Evidence((1,1),((0,1),(0,1)))
    assert [check(e,[s],new,cells=200).upper for s in old]==[Q(1,4)]*2
    v=check(e,old,new,boxes=9,cells=200)
    assert v.sharp and v.lower==-Q(3,4)and v.upper==0
    assert check(e,new,old,boxes=9,cells=200).lower==0
    # Non-nested programs give a signed difference, not a free signal.
    for k in [1,3,10**46]:
        for w,lo,hi,best,example,native in (
            (3,0,3,Q(1,2),(0,2),1),(5,-2,2,Q(4,5),(-1,2),2)):
            panel=Evidence((k,)*w,((lo,hi),)*2)
            m=(0,)+(1,)*(w-1)
            n=(0,0)+(1,)*(w-2)
            def gap(t):
                b=direct(tuple(t[i]for i in m),(1,)*w)
                a=direct(tuple(t[i]for i in n),(1,)*w)
                return [v-u for u,v in zip(a,b)]
            corners=[gap(y)[1]for y in product((lo,hi),repeat=2)]
            if w==3:assert set(corners)=={0}
            cert=check(panel,[n],[m],cells=2000)
            rounded=check(panel,[n],[m],boxes=100,cells=2000,rounded=True)
            assert rounded.sharp and rounded.work.cells==0
            assert cert.sharp and cert.upper==best
            assert gap(example)[1]==rounded.upper==native
    cases=0
    for a in ((2,3,5),(2,2,6),(1,3,6),(4,2,2,4),(3,3,3,3,4)):
        # Concrete coupling realizes the specified marginals.
        twice=sum(a)
        S=twice//2
        assert 2*S==twice
        items=tuple(i for i,k in enumerate(a) for j in range(k))
        fixed=len(a)
        n=(fixed+1,)*(4*S)+items*2
        m=(fixed,)*(2*S)+items*3
        e=Evidence((1,)*(8*S),((0,1),)*fixed+((-10,-10),(10,10)))
        exact=check(e,[n],[m],cells=200000)
        sums=[sum(x*y for x,y in zip(a,v))for v in product((0,1),repeat=fixed)]
        expected=max(-140*S+y-8*max(0,y-S)for y in sums)
        assert exact.sharp and exact.upper*16*S==expected
        assert (expected==-139*S)==(S in sums)
        cases+=1
    # Large irreducible mass. Do not allocate a capacity table.
    e=Evidence((10**60,10**60+1),((-2,4),(-9,3)))
    v=check(e,[(0,1)],[(1,0)],cells=200000)
    assert v.work.cells==v.work.max_slots==0 and not v.sharp
    return dict(integer_examples=6,partition=cases,large_skip=1,menu_gap=1)


if __name__=='__main__':print(run())
