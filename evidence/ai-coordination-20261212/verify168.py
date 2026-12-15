"""Integer target and certificate verifier, independent of the band enumeration."""
from collections import Counter
from fractions import Fraction as Q
from itertools import product
import subprocess

if not __debug__:
    raise RuntimeError("keep assertions on")


def point(column):
    n = len(column)
    return (int(Q(sum(column), n)), int(Q(sum(sorted(list(column)*4)[:n]), n)))


def evaluate(z, item):
    group,p,q,c,low,high = item
    mean, tail = point(z[group])
    x = mean + Q(p,q)*(tail-mean)
    whole = int(abs(x))
    whole += abs(x) - whole >= Q(1,2)
    return max(low,min(high,c + (-whole if x < 0 else whole)))


def encode(boxes, jobs, queries, limit):
    body = [len(boxes[0]),len(boxes),len(jobs),len(queries),limit]
    for box in boxes:
        assert len(box)==body[0]
        for low,high in box:
            assert type(low) is int and type(high) is int and low<=high
            body.extend((low,high))
    for row in jobs:
        body.extend(row)
    for pair in queries:
        for members in pair:
            body.extend((len(members), *members))
    return ' '.join(map(str,body))+'\n'


def run(binary, parcels):
    raw = ''.join(encode(*p) for p in parcels)
    result = subprocess.run([binary],input=raw.encode('ascii'),stdout=subprocess.PIPE,check=True,timeout=240)
    lines = iter(result.stdout.decode('ascii').splitlines())
    batches=[]
    for boxes, jobs, queries, _ in parcels:
        rows=[]
        for left,right in queries:
            d,u,i,cover,a,b,*v=map(int,next(lines).split())
            assert i in left and cover in (0,1) and d<=u
            z = [[lo for lo,_ in box] for box in boxes]
            g = jobs[i][0]
            assert all(lo<=x<=hi for x,(lo,hi) in zip(v, boxes[g],strict=True))
            assert point(v)==(a,b)
            z[g]=v
            scores = [evaluate(z,item) for item in jobs]
            assert max(scores[j] for j in left)==scores[i]
            assert scores[i]-max(scores[j] for j in right)==d
            rows.append((d,u))
        batches.append(rows)
    assert next(lines,None) is None
    return batches
