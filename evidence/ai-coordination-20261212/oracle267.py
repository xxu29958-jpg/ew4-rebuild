"""Rebuild redirected predictors from the exposed cells, not the C++ scores."""
from collections import Counter,namedtuple
if not __debug__:raise RuntimeError("assertions required")

Tile=namedtuple('Tile','dist active sea cost trees river bridge blocks seen defense adj')


def exposed(raw):
    i,*v=raw
    t=Tile(*v[:10],v[10:])
    assert len(t.adj)==6 and t.dist>=0 and t.seen in (0,1) and t.active in (0,1)
    assert t.defense==-1 or (t.seen and t.active and not t.sea)
    return i,t


def rebuild(graph,home,target,plain):
    q=Counter()
    def active(i):
        return i>=0 and graph[i].active
    def neighbors(i):
        q['rings']+=1
        return [(j,h,graph[h])for j,h in enumerate(graph[i].adj)if active(h)]
    def narrow(i):
        q['narrow']+=1
        t=graph[i]
        if t.cost>=6:return 0
        q['rings']+=1
        free={j for j,k in enumerate(t.adj)if active(k)and not graph[k].sea and graph[k].cost<4}
        pinch=any(not(free&{j,j+3}) and max(t.adj[j],t.adj[j+3])>=0 for j in range(3))
        base=20-3*len(free)if pinch and 2<=len(free)<=4 else 0
        return min(14,3+max(8,base)if t.river and t.bridge else base)
    assert graph[target].dist==0 and plain>0
    if not active(target):return (0,0),q
    t=graph[target]
    links=neighbors(target)
    if t.sea:
        width=sum(int(v.sea and not (t.blocks>>j&1)) for j,k,v in links)
    else:
        width=sum(not v.sea and v.cost<=plain+1 and not ((t.river&~t.bridge)>>j&1)for j,k,v in links)
    if home==target or not active(home):return (0,width),q
    place=home
    contributions=[]
    for _ in range(min(8,graph[home].dist)):
        if place==target:break
        q['steps']+=1
        choices=[(10 if v.sea else v.cost,k,d)for d,k,v in neighbors(place)if v.dist<graph[place].dist]
        if not choices:break
        _,place,d=min(choices)
        s=graph[place]
        back=(d+3)%6
        if s.sea:contributions.append(10)
        else:
            if s.river>>back&1:contributions.append(9 if s.bridge>>back&1 else 24)
            contributions.extend([18 if s.cost>=plain+2 else 7 if s.cost>plain or s.trees else 0,
                                  narrow(place),18 if s.defense>=70 else 10 if s.defense>=30 else 0])
    if not t.sea:
        # Preserve the existing approach and destination terms separately.
        count=sum(v.defense>=30 for _,_,v in neighbors(target))
        contributions.extend([narrow(target),16 if t.defense>=70 else 8 if t.defense>=30 else 0,6*min(3,count)])
    q['reached']+=int(place==target)
    q['clipped']+=int(sum(contributions)>=100)
    return (min(100,sum(contributions)),width),q


def lookup(it,t,cache,serial,take,totals):
    country,cycle,line,front,old,dest,origin,sampled=t
    key=(country,origin,dest)
    assert old!=dest and 0<=front<=1 and sampled in (0,1)
    hit=key in cache
    price=Counter()
    if hit:
        compares=list(cache).index(key)+1
    else:
        compares=len(cache)
        tag,*meta=next(it).split()
        assert tag=='G'
        j,who,h,d,plain,count=map(int,meta)
        assert (who,h,d)==key and serial==j and count>0
        graph={}
        for _ in range(count):
            a,*words=next(it).split()
            assert a=='D'
            id,cell=exposed(list(map(int,words)))
            assert id not in graph
            graph[id]=cell
        cache[key]=rebuild(graph,h,d,plain)
        price=cache[key][1]
        totals.update(price)
    tag,*nums=next(it).split()
    assert tag=='A'
    seq,warm,steps,narrow,probes,x,y,u,v,on=map(int,nums)
    assert (seq,warm,probes,on)==(serial,hit,compares,take)
    assert (steps,narrow)==(price['steps'],price['narrow'])
    assert (u,v)==cache[key][0] and 0<=x<=100 and 0<=y<=6
    totals.update(lookups=1,warm=int(hit),probes=probes,sampled=sampled,miss=int(not hit),
                  changed=int((x,y)!=(u,v)),choke=int(x!=u),width=int(y!=v),
                  old_larger=int(x>u),old_wider=int(y>v),rings_reused=cache[key][1]['rings']*int(hit))
    totals['max_entries']=max(totals['max_entries'],len(cache))
    return t+[x,y,u,v]
