"""Compile opening battle maps from the same deployed records used by the game."""
from functools import lru_cache
from math import atan,cos,degrees,hypot,radians,sinh
from pathlib import Path
import hashlib
import json
import struct
import xml.etree.ElementTree as ET

from operation_theatres import THEATRES, HOME, CORPS, SECTORS
from world_physical import DATA, shores
from world_settlements import RENAMED
from world_tactical_1805 import COUNTRIES, OBJECTIVES

W,H = 940,436
INK, PAPER, BLUE, RED, ALLY = "#323f39","#f0e8d4","#194b68","#9c4637","#51705a"
TAGS = [c[0] for c in COUNTRIES]
NAMES = [c[3].split(" · ")[0] for c in COUNTRIES]
GEO = {"baltic":[("波罗的海",19,56)],"deccan":[("阿拉伯海",69,18)],"brazil":[("南大西洋",-32,-20)],"america":[("大西洋",-69,38)],"china":[("东海",126,29)],"levant":[("黑海",34,42)],"danube":[("阿尔卑斯山",10.5,46.1),("多瑙河",13.2,48.5)],
       "atlantic":[("大 西 洋",-12,35.8)],"java":[("苏 门 答 腊",100.8,-1),("爪 哇 岛",110,-7.2)],
       "east":[("波 罗 的 海",19,57)],"caribbean":[("加 勒 比 海",-80,16.8)],
       "india":[("印 度 洋",73,-9)]}

GEO.update({"italy":[("亚得里亚海",16,42)],"maghreb":[("直布罗陀海峡",-5.5,35.9)],
            "persia":[("扎格罗斯山脉",47.8,34.3)],"pacific":[("对马海峡",129.5,34.4)],
            "mekong":[("湄公河",104.3,15)],"punjab":[("印度河",71.2,30.5)],"nile":[("尼罗河",31.2,29.3)]})

def node(parent,tag,**attrs):
    return ET.SubElement(parent,tag,{k.replace('_','-'):str(v) for k,v in attrs.items()})

def caption(parent,x,y,text,size,ink=INK,anchor="start",bold=False,**attrs):
    n=node(parent,"text",x=round(x,1),y=round(y,1),font_size=size,fill=ink,text_anchor=anchor,
           font_weight="bold" if bold else "normal",**attrs)
    n.text=text
    return n

def line(parent,pts,color,width=1,**attrs):
    pairs=" ".join(f"{x:.1f},{y:.1f}" for x,y in pts)
    return node(parent,"polyline",points=pairs,fill="none",stroke=color,stroke_width=width,
                stroke_linecap="round",stroke_linejoin="round",**attrs)

def coordinates(world_point):
    u,v=world_point
    from world_overview import NORTH,SOUTH
    return u*360-180,degrees(atan(sinh(NORTH-v*(NORTH-SOUTH))))

def projection(theatre):
    if theatre=="world":
        return lambda lon,lat:((lon+180)*W/360,(77-lat)*(H-44)/138+5)
    _,cx,cy,span=THEATRES[theatre]
    scale=W/span
    ys=scale/cos(radians(cy))
    return lambda lon,lat: (W*.50+(lon-cx)*scale,H*.51-(lat-cy)*ys)

def visible(points):
    xs,ys=zip(*points)
    return max(xs)>0 and min(xs)<W and max(ys)>0 and min(ys)<H

@lru_cache(maxsize=1)
def geography():
    return shores(),json.loads((DATA/"chart_rivers.json").read_text(encoding="utf8"))

@lru_cache(maxsize=7)
def chart_relief(theatre):
    """Vectorise subdued, geographically located elevation bands once per chart."""
    import numpy as np
    from scipy import ndimage
    from tempfile import TemporaryDirectory
    from PIL import Image,ImageDraw,ImageFilter
    import vtracer
    yy,xx=np.indices((H,W))
    if theatre=="world":
        lon=xx*360/W-180;lat=77-(yy-5)*138/(H-44)
    else:
        _,cx,cy,span=THEATRES[theatre]
        lon=(xx-W*.5)*span/W+cx
        lat=cy-(yy-H*.51)*span*cos(radians(cy))/W
    from board_surface import earth
    coast,_,cover=earth()
    u=(lon+180)/360;v=(90-lat)/180
    mask=ndimage.map_coordinates(coast,[v*coast.shape[0],u*coast.shape[1]],order=1)>127
    gray=sum(k*ndimage.map_coordinates(cover[:,:,i],[v*cover.shape[0],u*cover.shape[1]],order=1)
             for i,k in enumerate((.3,.55,.15)))
    shade=np.clip((200-gray)*.32+(gray-ndimage.gaussian_filter(gray,4))*(-.38),-7,34)
    image=np.empty((H,W,3),dtype=np.uint8)
    for i,(paper,sea) in enumerate(zip((236,231,207),(180,205,203))):
        image[:,:,i]=np.where(mask,paper-shade*(.85,1.03,1.23)[i],sea).clip(0,255)
    with TemporaryDirectory() as temp:
        input_png=Path(temp)/"wash.png";output=Path(temp)/"wash.svg"
        Image.fromarray(image).filter(ImageFilter.MedianFilter(3)).quantize(14,dither=Image.Dither.NONE).convert("RGB").save(input_png)
        vtracer.convert_image_to_svg_py(str(input_png),str(output),colormode="color",hierarchical="stacked",
                mode="spline",filter_speckle=6,color_precision=7,layer_difference=6,path_precision=1)
        group=ET.Element("g",{"id":"physical-relief"})
        for element in ET.parse(output).getroot():
            if element.tag.endswith("}path") and element.get("d","").strip():
                node(group,"path",**element.attrib)
        return ET.tostring(group)

def basemap(theatre):
    point=projection(theatre)
    root=ET.Element("svg",dict(xmlns="http://www.w3.org/2000/svg",width=str(W),height=str(H),
                               viewBox=f"0 0 {W} {H}",**{"font-family":"Microsoft YaHei, Noto Sans CJK SC, sans-serif"}))
    node(root,"rect",width=W,height=H,fill="#b4cdcb")
    coast,rivers=geography()
    for land,ring in coast:
        xy=[point(*p) for p in ring]
        if not visible(xy): continue
        attrs=dict(fill="#e9e4cc" if land else "#b4cdcb",stroke="#929f90",stroke_width=".8")
        node(root,"polygon",points=" ".join(f"{x:.1f},{y:.1f}" for x,y in xy),**attrs)
    root.append(ET.fromstring(chart_relief(theatre)))
    for reach in rivers:
        xy=[point(*p) for p in reach]
        if visible(xy):line(root,xy,"#86a5a6",1.5 if theatre!="world" else .55)
    for lon in range(-180,181,5 if theatre!="world" else 30):
        x,_=point(lon,0)
        if 0<x<W:line(root,[(x,0),(x,H)],"#808d7d",.6,opacity=".42",stroke_dasharray="3 6")
    for lat in range(-50,76,5 if theatre!="world" else 20):
        _,y=point(0,lat)
        if 0<y<H:line(root,[(0,y),(W,y)],"#808d7d",.6,opacity=".42",stroke_dasharray="3 6")
    return root

def coalition(tag):
    return COUNTRIES[TAGS.index(tag)][1]

def unit_color(tag,selected):
    if tag==selected:return BLUE
    return ALLY if coalition(tag)==coalition(selected) else RED

def symbol(group,x,y,kind,color):
    node(group,"rect",x=x-10,y=y-6,width=20,height=12,fill=PAPER,stroke=color,stroke_width=2.3)
    if kind=="gun":
        node(group,"circle",cx=x,cy=y,r=3.2,fill=color)
    elif kind=="fleet":
        line(group,[(x-7,y),(x-4,y+3),(x+4,y+3),(x+7,y)],color,1.8)
        line(group,[(x,y+2),(x,y-4)],color,1.8)
    else:
        line(group,[(x-9,y+5),(x+9,y-5)],color,1.6)
        if kind=="foot":line(group,[(x-9,y-5),(x+9,y+5)],color,1.6)

def overlaps(a,b):
    return max(0,min(a[2],b[2])-max(a[0],b[0]))*max(0,min(a[3],b[3])-max(a[1],b[1]))

def label_box(x,y,width,high,taken):
    best=None
    for dy in (0,-30,30,-58,58,-88,88):
        for right in (1,-1):
            for reach in (16,46,80):
                left=x+reach if right>0 else x-reach-width
                left=max(8,min(W-width-8,left))
                top=max(54,min(H-high-37,y-high/2+dy))
                box=(left,top,left+width,top+high)
                gap=hypot(max(left-x,x-box[2],0),max(top-y,y-box[3],0))
                cost=sum(overlaps(box,other) for other in taken)*500+gap+abs(dy)*.03
                if best is None or cost<best[0]:best=(cost,box)
    taken.append(best[1])
    return best[1]

def direction(root,a,b,color,curve):
    dx,dy=b[0]-a[0],b[1]-a[1]
    dist=hypot(dx,dy)
    if dist<12:return
    nx,ny=-dy/dist,dx/dist
    mid=((a[0]+b[0])/2+nx*curve,(a[1]+b[1])/2+ny*curve)
    node(root,"path",d=f"M {a[0]:.1f} {a[1]:.1f} Q {mid[0]:.1f} {mid[1]:.1f} {b[0]:.1f} {b[1]:.1f}",
         fill="none",stroke=color,stroke_width=3.2,stroke_dasharray="9 4",opacity=".90")
    ux,uy=b[0]-mid[0],b[1]-mid[1]
    length=hypot(ux,uy)
    ux,uy=ux/length,uy/length
    px,py=b[0]-ux*10,b[1]-uy*10
    node(root,"polygon",points=f"{b[0]},{b[1]} {px-uy*4},{py+ux*4} {px+uy*4},{py-ux*4}",fill=color)

def heading(root,title,local):
    width=42+len(title)*23
    node(root,"rect",x=0,y=0,width=width,height=47,fill="#253e3c")
    node(root,"rect",x=0,y=0,width=6,height=47,fill="#c49c55")
    caption(root,16,32,title,24,"#fff0cc",bold=True)
    node(root,"rect",x=0,y=H-31,width=W,height=31,fill="#f3ecda")
    line(root,[(0,H-31),(W,H-31)],"#a4a18a",1)
    if local:
        for i,(ink,name) in enumerate(((BLUE,"本国"),(ALLY,"友军"),(RED,"敌军"))):
            x=13+i*82
            node(root,"rect",x=x,y=H-19,width=17,height=9,fill=ink)
            caption(root,x+24,H-8,name,15)
        line(root,[(264,H-15),(296,H-15)],BLUE,2,stroke_dasharray="6 3")
        caption(root,302,H-8,"目标方向",15)
        line(root,[(395,H-15),(429,H-15)],"#9b8059",2,stroke_dasharray="7 4")
        caption(root,435,H-8,"战区分界",15)
        caption(root,W-14,H-8,"全局战区  ↗",16,BLUE,"end",True)
    else:
        caption(root,14,H-8,"框线为剧本战区范围",15)
        caption(root,W-14,H-8,"点选战区查看军团",16,BLUE,"end",True)

def regional_chart(theatre,selected,forces,objectives):
    root=basemap(theatre);point=projection(theatre)
    borders,areas=SECTORS[theatre]
    for border in borders:
        xy=[point(*p) for p in border]
        line(root,xy,"#efe1be",7)
        line(root,xy,"#9b8059",2.4,stroke_dasharray="12 6 2 6")
    taken=[]
    for name,lon,lat in areas:
        x,y=point(lon,lat)
        if not (10<x<W-10 and 48<y<H-50):continue
        caption(root,x,y,name,18,"#887653","middle",True,letter_spacing=2)
        taken.append((x-len(name)*11,y-19,x+len(name)*11,y+4))
    for name,lon,lat in GEO[theatre]:
        x,y=point(lon,lat)
        if 20<x<W-20 and 55<y<H-35:caption(root,x,y,name,13,"#728d85","middle")
    local=[]
    for f in forces:
        x,y=point(*f["position"])
        if 8<x<W-8 and 49<y<H-32:local.append((f,x,y))
    goals=[]
    for name,(lonlat,defend) in objectives.items():
        x,y=point(*lonlat)
        if 5<x<W-5 and 47<y<H-32:goals.append((name,x,y,defend))
    reserved=taken+[(x-11,y-9,x+11,y+9) for _,x,y in local]+[(x-5,y-5,x+5,y+5) for _,x,y,_ in goals]
    for i,(f,x,y) in enumerate(local):
        if f["country"]!=selected or f["target"] not in objectives:continue
        target=point(*objectives[f["target"]][0])
        if 0<target[0]<W and 37<target[1]<H-30:direction(root,(x,y),target,BLUE,(i%3-1)*20)
    for name,x,y,defend in goals:
        ink="#436457" if defend else "#963c29"
        node(root,"circle",cx=x,cy=y,r=5,fill=ink,stroke=PAPER,stroke_width=2)
        a,b,c,d=label_box(x,y,len(name)*15+8,19,reserved)
        line(root,[(x,y),(max(a,min(x,c)),max(b,min(y,d)))],ink,.9)
        caption(root,a+4,b+15,name,15,ink,bold=True,stroke=PAPER,stroke_width=3,paint_order="stroke")
    local.sort(key=lambda z:z[0]["country"]!=selected)
    for f,x,y in local:
        color=unit_color(f["country"],selected)
        title=f["name"]
        a,b,c,d=label_box(x,y,len(title)*17+16,24,reserved)
        line(root,[(x,y),(max(a,min(x,c)),max(b,min(y,d)))],color,1.4)
        node(root,"rect",x=a,y=b,width=c-a,height=d-b,fill="#f8f2df",stroke=color,stroke_width=1)
        node(root,"rect",x=a,y=b,width=4,height=d-b,fill=color)
        caption(root,a+8,b+18,title,16,color,bold=True)
    for f,x,y in reversed(local):
        symbol(root,x,y,f["kind"],unit_color(f["country"],selected))
    heading(root,THEATRES[theatre][0]+" · 开局部署",True)
    return root

# On the global sheet leader lines separate the closely spaced European charts.
LABELS={"baltic":(510,90),"deccan":(715,215),"brazil":(248,320),"america":(142,110),"china":(812,126),"levant":(645,166),"danube":(402,59),"east":(648,47),"atlantic":(320,151),"caribbean":(135,232),
        "india":(573,312),"java":(815,256)}

LABELS.update(italy=(440,205),maghreb=(300,240),persia=(775,73),pacific=(850,179),
              mekong=(795,320),punjab=(594,216),nile=(489,262))

def global_chart(selected,forces):
    root=basemap("world");point=projection("world"); boxes=[]
    for key,(name,cx,cy,span) in THEATRES.items():
        x,y=point(cx,cy)
        h=span*cos(radians(cy))*H/W
        l,t=point(cx-span/2,cy+h/2);r,b=point(cx+span/2,cy-h/2)
        node(root,"rect",x=l,y=t,width=r-l,height=b-t,fill="#bfa569",fill_opacity=".14",
             stroke="#827455",stroke_width=1.5,stroke_dasharray="6 4")
    for f in forces:
        x,y=point(*f["position"])
        node(root,"circle",cx=x,cy=y,r=3.5,fill=unit_color(f["country"],selected),stroke=PAPER,stroke_width=.8)
    for key,(name,cx,cy,span) in THEATRES.items():
        x,y=point(cx,cy);ax,ay=LABELS[key]
        count=sum(f["country"]==selected and f["theatre"]==key for f in forces)
        width=122 if count else 96
        l,t=ax-width/2,ay-15
        line(root,[(x,y),(ax,ay)],BLUE if count else "#776b51",1.5)
        node(root,"rect",x=l,y=t,width=width,height=29,fill="#284950" if count else PAPER,stroke="#766f55")
        caption(root,ax,ay+6,name+(f" · {count}" if count else ""),16,PAPER if count else INK,"middle",True)
        boxes.append(dict(key=key,box=[l/W,t/H,(l+width)/W,(t+29)/H],center=[x/W,y/H]))
    heading(root,"世界战区 · "+NAMES[TAGS.index(selected)],False)
    return root,boxes

def export(root,file,printed):
    import resvg_py
    svg=ET.tostring(root,encoding="utf-8")
    # Keep the editable vector outside the APK's staged assets.
    vector_dir=file.parents[3]/"operation-vectors"/file.parents[1].name
    vector_dir.mkdir(parents=True,exist_ok=True)
    (vector_dir/(file.stem+".svg")).write_bytes(svg)
    digest=hashlib.sha256(svg).digest()
    if digest in printed:return printed[digest]
    file.write_bytes(resvg_py.svg_to_bytes(svg_string=svg.decode(),width=W*2,height=H*2))
    printed[digest]=file.stem
    return file.stem

def build_operations(directory,roster,armies,marker,site_ids,points,tile_count):
    forces=[]
    for tag,records in CORPS.items():
        indices=[]
        for name,theatre,kind,members,target in records:
            indices.extend(members)
            tiles=[roster[tag][i] for i in members]
            if target is not None and target not in site_ids:raise ValueError(f"Unknown operational target {target}")
            lead=tiles[0]
            forces.append(dict(country=tag,name=name,theatre=theatre,kind=kind,tiles=tiles,
                position=coordinates(marker(lead)),commander=struct.unpack_from("<h",armies[lead],16)[0],target=target))
        if sorted(indices)!=list(range(len(roster[tag]))):raise ValueError(f"Unassigned or repeated {tag} deployment")
    charts=directory/"operations"
    charts.mkdir()
    import resvg_py
    live_regions = []
    for key, (name, cx, cy, span) in THEATRES.items():
        root = basemap(key)
        point = projection(key)
        borders, areas = SECTORS[key]
        for border in borders:
            line(root,[point(*xy) for xy in border],"#99855c",2,stroke_dasharray="10 6")
        for title, lon, lat in areas:
            x,y=point(lon,lat)
            if 12<x<W-12 and 18<y<H-12:caption(root,x,y,title,16,"#83795c","middle")
        svg = ET.tostring(root,encoding="unicode")
        (charts/("live-"+key+".png")).write_bytes(resvg_py.svg_to_bytes(svg_string=svg,width=W*2,height=H*2))
        live_regions.append(dict(key=key,name=name,cx=cx,cy=cy,span=span))
    locations=[[round(v,4) for v in coordinates(marker(tile))] for tile in range(tile_count)]
    live_goals=[]
    for tag in TAGS:
        group=[]
        for defend,names in zip((True,False),OBJECTIVES[tag]):
            for n in names:
                name=RENAMED.get(n,n)
                group.append(dict(name=name,tile=site_ids[name],defend=defend))
        live_goals.append(group)
    (charts/"live.json").write_text(json.dumps(dict(regions=live_regions,locations=locations,goals=live_goals,
          home=list(HOME)),ensure_ascii=False,separators=(",",":")),encoding="utf8")
    headers=[]
    printed={}
    sheets={}
    for i,tag in enumerate(TAGS):
        world,boxes=global_chart(tag,forces)
        name=tag+"-world"
        sheets[name]=export(world,charts/(name+".png"),printed)
        goals={}
        for defend,group in zip((True,False),OBJECTIVES[tag]):
            for original in group:
                name=RENAMED.get(original,original)
                goals[name]=(coordinates(points.get(name) or marker(site_ids[name])),defend)
        for key in THEATRES:
            name=tag+"-"+key
            sheets[name]=export(regional_chart(key,tag,forces,goals),charts/(name+".png"),printed)
        headers.append(dict(country=tag,home=HOME[i],regions=boxes))
    (charts/"index.json").write_text(json.dumps(dict(charts=headers,forces=forces,sheets=sheets),ensure_ascii=False),encoding="utf8")

