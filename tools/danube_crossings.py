"""Movement and printed hydrography share one pair of edge bits on both banks."""
from collections import defaultdict
from heapq import heappop, heappush
from math import dist

# Positions of the Upper Danube from Ulm through Regensburg to Vienna.
DANUBE = ((9.99,48.40),(10.78,48.71),(11.43,48.76),(12.09,49.02),
          (13.46,48.57),(14.28,48.30),(15.33,48.23),(16.37,48.21))
CORNERS=((2,-1),(2,1),(0,2),(-2,1),(-2,-1),(0,-2))

def add_crossings(projection,width,height,terrain,rivers,bridges):
    def point(lon,lat):
        return 4*width*projection.lon_to_u(lon),3*(height-1)*projection.lat_to_v(lat)
    owners=defaultdict(list)
    waypoints=[point(*site) for site in DANUBE]
    west=min(point(7.75,48.58)[0],point(8.27,50)[0])-8
    north=min(p[1] for p in [*waypoints,point(8.27,50)])-8
    south=max(p[1] for p in waypoints)+8
    for row in range(height):
        for col in range(width):
            tile=row*width+col
            if terrain[tile]==1:continue
            x=col*4+2*(row%2)
            y=row*3
            if not (west<=x<=waypoints[-1][0]+12 and north<=y<=south):continue
            corners=[(x+dx,y+dy) for dx,dy in CORNERS]
            for side,a in enumerate(corners):
                edge=tuple(sorted((a,corners[(side+1)%6])))
                owners[edge].append((tile,side))
    banks={edge:sides for edge,sides in owners.items() if len(sides)==2}
    graph=defaultdict(list)
    for a,b in banks:graph[a].append(b);graph[b].append(a)
    def nearest_edge(edges,site):
        return min(edges,key=lambda e:dist(tuple((a+b)/2 for a,b in zip(*e)),site))
    def bridge(edge):
        for tile,side in banks[edge]:bridges[tile]|=1<<side
    rhine=[e for e,sides in banks.items() if all(rivers[t]&(1<<i) for t,i in sides)]
    mainz=nearest_edge(rhine,point(8.27,50.0))
    bridge(mainz)  # Mainz pontoon bridge, in use from 1661.
    path=set()
    for p,q in zip(waypoints,waypoints[1:]):
        start=min(graph,key=lambda v:dist(p,v)); end=min(graph,key=lambda v:dist(q,v))
        queue=[(0,start)]; cost={start:0}; previous={}
        while queue:
            total,node=heappop(queue)
            if node==end:break
            if total!=cost[node]:continue
            for other in sorted(graph[node]):
                candidate=total+dist(node,other)+.5*abs(dist(other,p)+dist(other,q)-dist(p,q))
                if candidate>=cost.get(other,float("inf")):continue
                cost[other]=candidate;previous[other]=node;heappush(queue,(candidate,other))
        while end!=start:
            prev=previous[end];path.add(tuple(sorted((end,prev))));end=prev
    for edge in path:
        for tile,side in banks[edge]:rivers[tile]|=1<<side
    bridge(nearest_edge(path,point(12.09,49.02)))  # Regensburg stone bridge.
    return next((tile,side) for tile,side in banks[mainz] if side<3)

