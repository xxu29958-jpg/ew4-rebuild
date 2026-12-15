"""Secondary checks of the last, previously unobserved visit in each extended tree."""
from collections import Counter, defaultdict
from pathlib import Path
import sys
local = Path(__file__).resolve().parent
base = Path(sys.argv[1]) if len(sys.argv)>1 else local
sys.path.insert(0, str(base))
from tails189 import read, question
from readshadow189 import read_shadow

if not __debug__:
    raise RuntimeError("enable checks")


def result(t):
    return tuple(t[5:9]+t[12:18])


def questions(base, rows):
    archive, truth, _, _ = read_shadow(base,base)
    cases = {x.idx:x for x in archive.both}
    tracks = {}
    closed = defaultdict(list)
    for _, q in read(rows,"paths200")["schedules"]:
        x = cases[tuple(q["case"])]
        paths = defaultdict(list)
        records = []
        for j,t in enumerate(q["rows"]):
            i, draw = t[:2]
            prior = paths[i]
            assert all(r[3]<r[4] for r in prior)
            key = (True,x.idx[0],i,tuple(r[1] for r in prior)+(draw,))
            if t[3]<t[4]:
                assert truth.setdefault(key,result(t)) == result(t), (key,j,x.idx)
            elif j >= len(x.path):
                assert j == len(q["rows"])-1
                closed[key].append(x.idx)
            prior.append(t)
            records.append((key,t))
        tracks[x.idx] = (x,q,records)
    missing = closed.keys()-truth.keys()
    maximal = sorted(key for key in missing if not any(
        y[:3]==key[:3] and len(y[3])>len(key[3]) and y[3][:len(key[3])]==key[3] for y in missing))
    return archive,truth,tracks,closed,maximal


def attach(archive, truth, tracks, jobs, extra):
    count = 0
    for key, (claim, data) in zip(jobs, extra, strict=True):
        masked,j,i,draws = key
        assert masked and len(draws) == len(data)
        x = next(x for x,q,p in tracks.values() if x.idx[0]==j and i in x.weights)
        assert claim[:2] == [x.weights[i][4],x.weights[i][2]]
        cursor = 1
        for k,r in enumerate(data):
            draw,b,a,v,valid,h,cut,c1,c2,c3,nr,nc,nf,u,l,w,cut3,cut4,base = r
            assert draw==draws[k] and b==cursor<a<96 and a-b==1+c1+c2+c3
            assert valid and not (cut or cut3 or cut4)
            cursor = a
            q = masked,j,i,draws[:k+1]
            value = (v,valid,h,cut,nr,nc,nf,u,l,w)
            assert truth.setdefault(q,value)==value, (q,value,truth[q])
        assert cursor == claim[-1]
        count += cursor
    return count


def inspect(folder, old, where):
    archive, truth, tracks, closed, tasks = questions(folder,old)
    paid = attach(archive,truth,tracks,tasks,read(where,"extra203"))
    assert closed.keys() <= truth.keys()
    stats = Counter()
    sample = []
    for idx,(x,q,records) in tracks.items():
        original = x.winner
        winner, = [r[0] for r in q["offers"] if r[-1]]
        scores = {i:g for i,p,n,h,g,w in q["offers"]if n}
        key,t = records[-1]
        extended = len(records)>len(x.path)
        if not extended:
            assert all(r[0:2]==list(old[:2])for (a,r),old in zip(records,x.path))
        def choose(values):
            table = {i:x.value(i,v) for i,v in values.items() if v}
            return x.select(table),table
        prior = defaultdict(list)
        for token,r in records[:-1]:
            assert r[6]
            prior[r[0]].append(r[5])
        def query(value):
            changed = {i:list(v) for i,v in prior.items()}
            if value is not None:
                changed.setdefault(t[0],[]).append(value)
            return choose(changed)
        assert (winner,scores) == query(t[5] if t[6] else None)
        correct = truth[key]
        replacement, updated = query(correct[0])
        without, omit = query(None)
        capped = t[3]==t[4] and extended
        error = t[5]-correct[0] if t[6] else 0
        if extended and not capped:
            assert not error and result(t)==correct
        if not extended:
            assert not error
        if capped:
            stats.update(capped=1, bad_return=bool(error), partial=result(t)!=correct,
                         over=error>0, under=error<0, failed=not t[6], physical_error=abs(error),
                         different=winner!=replacement, provisional=winner!=without,
                         unsupported=winner!=replacement and winner!=original,
                         would_change=replacement!=original, selected=t[0]==winner,
                         suspicious=winner!=without and bool(error))
        stats.update(changed=winner!=original, full_change=replacement!=original,
                     decision_ok=winner==replacement, omit_ok=without==replacement,
                     if_only_drop_cut=(without if capped else winner)==replacement,
                     error_old=abs(x.path[-1][5]-truth[question(x,x.path[-1])][0]))
        if winner != replacement or (winner != original and winner!=without and capped):
            sample.append([idx,original,winner,replacement,without,t[0],t[1],t[5],correct[0],t[6],
                           scores.get(t[0]),updated.get(t[0])])
    assert (len(closed),len(tasks),paid)==(131,93,4585)
    assert [stats[k] for k in ("capped","partial","bad_return","over","under","failed")] == [166,147,114,89,25,4]
    assert [stats[k] for k in ("changed","different","unsupported","full_change")] == [24,11,9,19]
    return stats,sample,(len(closed),len(tasks),paid)


if __name__=="__main__":
    rows = Path(sys.argv[2]) if len(sys.argv)>2 else local
    a,b,c = inspect(base,rows,local)
    print(c,a)
    print('deltas',len(b))
    for r in b[:16]:
        print(*r)
