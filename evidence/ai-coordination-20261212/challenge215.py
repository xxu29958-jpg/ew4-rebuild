"""Judge shared_draw_test and block215 against an independent evaluator.

Inputs from stdin are distinct 32-bit decimal seeds, one per line.
The reference days 64..191 never appear in the online policy.
"""
from collections import Counter
from pathlib import Path
import hashlib
import json
import subprocess
import sys

sys.path.insert(0,str(Path(__file__).resolve().parent))
import depot215 as depot
import frames215

def assess(seeds):
    stats=Counter()
    for seed in seeds:
        a,b=(depot.solve(seed,m)[0] for m in (False,True))
        stats["changed"]+=a[5]!=b[5]
        if a[5]==b[5]:
            stats["unchanged"]+=1
            continue
        # Identical policies have zero difference, no extra reference needed.
        # The second period evaluates decisions, never generates candidates.
        values=[[depot.asset(seed,d,i)[1]for d in range(64,192)]for i in range(2)]
        ref=[depot.score(row)[-1]for row in values]
        delta=ref[b[5]]-ref[a[5]]
        stats["positive" if delta>0 else "negative" if delta<0 else "even"]+=1
        stats["net"]+=delta
        stats["worst"]=min(stats["worst"],delta)
        stats["best"]=max(stats["best"],delta)
        stats["old_loss_on_changes"]+=max(ref)-ref[a[5]]
        stats["new_loss_on_changes"]+=max(ref)-ref[b[5]]
        # Distributional sensitivity to the second, disjoint time window.
        sign=lambda x:(x>0)-(x<0)
        first,second=([depot.score(row[k:k+64])[-1] for row in values] for k in (0,64))
        stats["two_window_sign_switch"]+=sign(first[0]-first[1])*sign(second[0]-second[1])<0
    assert stats['old_loss_on_changes']-stats['new_loss_on_changes']==stats['net']
    return dict(stats)

def judge(draw,blocks,seeds):
    assert len(set(seeds))==len(seeds)>=1 and all(type(s) is int and 0<=s<2**32 for s in seeds)
    raw=''.join(str(s)+'\n'for s in seeds).encode('ascii')
    out=subprocess.run([blocks],input=raw,capture_output=True,timeout=120,check=True)
    assert int(out.stdout.split()[0])==len(seeds)
    exact=depot.run(draw,seeds)
    more=frames215.audit(seeds)
    quality=assess(seeds)
    assert quality['changed']==exact['winner_changed']
    return dict(seed_digest=hashlib.sha256(raw).hexdigest(),blocks=len(seeds),
                delivery=exact,poststate=more,future=quality)

if __name__=='__main__':
    if not __debug__:raise RuntimeError('assertions required')
    draw,blocks=map(lambda p:Path(p).resolve(),sys.argv[1:3])
    print(json.dumps(judge(draw,blocks,[int(line)for line in sys.stdin]),sort_keys=True))
