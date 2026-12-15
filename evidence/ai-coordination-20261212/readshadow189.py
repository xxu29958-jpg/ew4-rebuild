"""Restore paid prefixes and forensic answers without changing recorded policy."""
from tails189 import Archive,question,read

def read_shadow(here,where):
    archive=Archive(here,where)
    answers=archive.db.copy()
    sizes=[]
    unseen=set()
    qs=read(where,"queries189")
    for question_key,(claim,bundle) in zip(archive.pending,qs,strict=True):
        masked,k,i,draws=question_key
        obj=archive.capped[question_key][0]
        first,fee,cost=claim
        assert first==obj.weights[i][4]and fee==obj.weights[i][2]and 1<cost<=96
        assert len(bundle)==len(draws) and cost<96
        cursor=1
        sizes.append(cost)
        for ix,entry in enumerate(bundle):
            t,b,a,v,valid,depth,cut,p2,p3,p4,n2,n3,n4,k2,k3,k4,cut3,cut4,initial=entry
            assert t==draws[ix] and cursor==b and b<a<=cost and 1+p2+p3+p4==a-b
            cursor=a
            if (not valid or cut or cut3 or cut4 or (n3 and not p4 and a==96)):
                assert a==96
                break
            ans=tuple(entry[3:7]+entry[10:16])
            prefix=masked,k,i,draws[:ix+1]
            if ix+1<len(draws):
                assert archive.db[prefix]==ans
            assert answers.setdefault(prefix,ans)==ans,(prefix,answers[prefix],ans)
        assert cursor==cost
        if question_key not in answers:
            unseen.add(question_key)
    assert (len(qs),sum(sizes),max(sizes),len(unseen))==(246,12900,92,0)
    return archive,answers,sizes,unseen
