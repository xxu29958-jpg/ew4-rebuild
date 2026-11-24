"""Render continuous shaded relief and water for every playable map.
Geography is displaced continuously near mismatched board coasts. Tile centres
remain authoritative; the artwork never changes a terrain class or crossing.
"""
from functools import lru_cache
import json
from pathlib import Path
import struct
import numpy as np
from scipy import ndimage
from PIL import Image, ImageDraw, ImageFilter
from board_geography import BoardGeography
from board_landforms import PrintedTerrain
from prepare_regional_relief import REGIONS
from world_physical import DATA, coast_mask
from board_rivers import stream_mask

CELL=16
SCALE=6
CHUNK=768

def sample(field,y,x,order=1):
    return ndimage.map_coordinates(field,[y,x],order=order,mode="nearest",prefilter=False)

def grid_sample(field,row,col):
    h,w=field.shape
    a=np.floor(row).astype(int)
    frac=np.clip(row-a,0,1)
    a=np.clip(a,0,h-1)
    b=np.minimum(a+1,h-1)
    def along(r):
        xx=np.clip(col-.5*(r%2),0,w-1)
        l=xx.astype(int)
        return field[r,l]*(1-xx+l)+field[r,np.minimum(l+1,w-1)]*(xx-l)
    return (along(a)*(1-frac)+along(b)*frac).astype("f")

@lru_cache(maxsize=1)
def earth():
    size=(6144,3072)
    def point(lon,lat):return (lon+180)*size[0]/360,(90-lat)*size[1]/180
    coast=np.array(coast_mask(size,point))
    rivers=Image.new("L",size)
    pen=ImageDraw.Draw(rivers)
    for reach in json.loads((DATA/"chart_rivers.json").read_text(encoding="utf8")):
        pts=[point(*p) for p in reach]
        if max(p[0] for p in pts)-min(p[0] for p in pts)<size[0]*.5:
            pen.line(pts,fill=255,width=1,joint="curve")
    with Image.open(DATA/"physical-land.jpg") as im:
        colour=np.array(im)
    return coast, np.asarray(rivers.filter(ImageFilter.GaussianBlur(.58))), colour

@lru_cache(maxsize=1)
def coast_distance():
    land=earth()[0]>127
    inside=ndimage.distance_transform_edt(land).astype("f")
    outside=ndimage.distance_transform_edt(~land).astype("f")
    return (inside-outside-np.where(land,.5,-.5)).astype("f")

@lru_cache(maxsize=1)
def heights():
    with Image.open(DATA/"terrain-heights.png") as image:
        return np.array(image,dtype=np.float32)*4-12000

def elevation(lon,lat):
    field=heights()
    east=(lon+180)*8192/360
    south=(1-np.arcsinh(np.tan(np.radians(np.clip(lat,-82,82))))/np.pi)*4096-1280
    return sample(field,south,east)

@lru_cache(maxsize=len(REGIONS))
def regional_relief(name):
    with Image.open(DATA / "terrain-detail" / (name + ".png")) as image:
        return np.array(image)


def fine_shading(lon, lat):
    east = (lon + 180) * (32768 / 360)
    south = (1 - np.arcsinh(np.tan(np.radians(np.clip(lat, -82, 82)))) / np.pi) * 16384
    result = np.zeros_like(lon)
    for name, (west, last_x, north, last_y) in REGIONS.items():
        left, right = west * 256, (last_x + 1) * 256
        top, bottom = north * 256, (last_y + 1) * 256
        if east.max() < left or east.min() >= right or south.max() < top or south.min() >= bottom:
            continue
        edge = np.minimum(np.minimum(east-left, right-east), np.minimum(south-top, bottom-south))
        weight = np.clip(edge / 32, 0, 1)
        value = sample(regional_relief(name), south-top, east-left).astype("f")
        result += (value-128) * .5 * weight
    return result


@lru_cache(maxsize=1)
def brush_grain():
    # Borrow the scale and orientation of the printed rock and foliage strokes.
    # Randomising their Fourier phases removes every motif and its outer contour.
    atlas=Image.open(DATA.parent/"artwork/relief/landforms.png").convert("L")
    rng=np.random.default_rng(1805)
    fields=[]
    for slot in (0,2,3):
        x=slot%3*300;y=slot//3*220
        patch=np.asarray(atlas.crop((x+80,y+138,x+208,y+202)),dtype="f")
        patch-=ndimage.gaussian_filter(patch,4)
        noise=rng.normal(size=patch.shape)
        phases=np.fft.rfft2(noise)
        spectrum=abs(np.fft.rfft2(patch))*phases/np.maximum(abs(phases),.001)
        value=np.fft.irfft2(spectrum,s=patch.shape,axes=(0,1))
        fields.append((value/max(value.std(),.01)).astype("f"))
    return fields

def plate_geometry(cells, projection=None):
    rows,cols=cells.shape
    height=((rows+1)*54+3)//4
    width=(cols+1)*CELL
    yy,xx=np.indices((height,width),dtype="f")
    col=(xx-CELL/2)/CELL;row=(yy-9)/13.5
    cy,cx=np.indices(cells.shape)
    px=(cx*CELL+CELL/2+(cy%2)*CELL/2).astype(int)
    py=(cy*13.5+9).round().astype(int)
    geo=BoardGeography(cols,rows,projection)
    # A coarse geographic mesh suffices for projecting high-resolution source imagery.
    my,mx=np.indices((height//8+2,width//8+2),dtype="f")
    lo,la=geo.location((mx*8-8)/CELL,(my*8-9)/13.5)
    lon=sample(lo.astype("f"),yy/8,xx/8)
    lat=sample(la.astype("f"),yy/8,xx/8)
    coast,_,_=earth()
    actual=sample(coast,(90-lat)*coast.shape[0]/180,(lon+180)*coast.shape[1]/360)>127
    land=cells!=1
    # Pull real coasts towards a conflicting playable centre before drawing the
    # material. Ground colour, river valleys and shoreline receive the same warp.
    tx=np.zeros_like(cells,dtype="f");ty=np.zeros_like(tx)
    for desired in (True,False):
        wrong=(land==desired)&(actual[py,px]!=desired)
        core=ndimage.binary_erosion(actual==desired,iterations=3)
        nearest=ndimage.distance_transform_edt(~core,return_distances=False,return_indices=True)
        j,i=py[wrong],px[wrong]
        dx=nearest[1,j,i]-i;dy=nearest[0,j,i]-j
        # Limit displacement so neighbouring drainage basins never fold over one another.
        strength=np.minimum(1,4/np.maximum(1,np.hypot(dx,dy)))
        tx[wrong]=dx*strength
        ty[wrong]=dy*strength
    gx=xx+ndimage.gaussian_filter(grid_sample(tx,row,col),3)
    gy=yy+ndimage.gaussian_filter(grid_sample(ty,row,col),3)
    lon=sample(lon,gy,gx);lat=sample(lat,gy,gx)
    gx=(lon+180)*coast.shape[1]/360; gy=(90-lat)*coast.shape[0]/180
    metres=np.maximum(.05,(np.hypot(*np.gradient(gx))+np.hypot(*np.gradient(gy)))*.5)
    signed=sample(coast_distance(),gy,gx)/metres
    center=signed[py,px]
    change=np.where(land,np.maximum(0,4-center),np.minimum(0,-4-center))
    corrected = signed + grid_sample(change, row, col)
    # Recover board-space distance before smoothing the corrected coastline.
    # Raw projection distances can otherwise erase narrow ports on a steep warp.
    inland = corrected > 0
    signed = (ndimage.distance_transform_edt(inland) - ndimage.distance_transform_edt(~inland)).astype("f")
    signed = ndimage.gaussian_filter(signed, 1.15)
    centre_y = cy * 13.5 + 9
    at_centres = sample(signed, centre_y, px)
    clearance = np.where(land, np.maximum(0, 2.5 - at_centres), np.minimum(0, -2.5 - at_centres))
    signed += grid_sample(clearance, row, col)
    if not np.array_equal(sample(signed, centre_y, px) > 0, land):
        raise ValueError("A coastline crossed a playable tile centre")
    assert np.array_equal(signed[py,px]>0,land),"Landings must agree with the original tiles"
    water=signed<0
    # The broad shelf follows the mass of the coast; a tiny reef cannot cast an ocean-wide halo.
    shelf=ndimage.gaussian_filter((~water).astype("f"),10)
    depth=np.clip(shelf*2,0,1)
    # Smooth biome cover along a slope. Coniferous woods, palms and arid land
    # modulate the continuous geographic master without a visible hex outline.
    woodland=ndimage.gaussian_filter(grid_sample(((cells>=3)&(cells<=6)).astype("f"),row,col),3.7)
    rock=ndimage.gaussian_filter(grid_sample((cells==9).astype("f")+.5*(cells==8),row,col),4)
    sand=ndimage.gaussian_filter(grid_sample(((cells==7)|(cells==2)).astype("f"),row,col),4)
    # Connect adjacent hill cells in a single height field. Smooth noise changes
    # the ridge axis before lighting, so a long upland has no repeated tile image.
    hills=ndimage.gaussian_filter(grid_sample((cells==8).astype("f"),row,col),4.5)
    rng=np.random.default_rng(1805)
    coarse=rng.normal(size=(height//17+3,width//22+3)).astype("f")
    detail=ndimage.map_coordinates(coarse,[yy/17,xx/22],order=3,mode="nearest")
    upland=hills*(13+6*np.tanh(detail))
    dy,dx=np.gradient(upland)
    hill_light=np.tanh((dx+dy)*1.3)*29 + hills*detail.clip(-1,1)*3
    return lon,lat,signed,depth,woodland,rock,sand,hill_light

def colour_tile(layers,streams,left,top,width,height,world):
    lon,lat,signed,depth,woodland,rock,sand,hill_light=layers
    yy,xx=np.indices((height,width),dtype="f")
    xx+=left; yy+=top
    bx,by=xx/SCALE,yy/SCALE
    def local(image):return sample(image,by,bx)
    lo,la=local(lon),local(lat)
    shore=local(signed)
    near_coast=local(depth)
    wood,stone,dry=local(woodland),local(rock),local(sand)
    _,rivers,colours=earth()
    u=(lo+180)/360;v=(90-la)/180
    land=np.stack([sample(colours[:,:,i],v*colours.shape[0],u*colours.shape[1]).astype("f") for i in range(3)],axis=2)
    z=elevation(lo,la)
    angular=360/8192
    # East/west source samples have the same real spacing as north/south
    # in Web Mercator after the latitude correction.
    metres_per_sample=4892*np.maximum(.15,np.cos(np.radians(la)))
    dx=(elevation(lo+angular,la)-elevation(lo-angular,la))/(2*metres_per_sample)
    ns=angular*np.cos(np.radians(la))
    dy=(elevation(lo,la+ns)-elevation(lo,la-ns))/(2*metres_per_sample)
    hillshade=18*np.tanh(3.6*(dx-dy))
    # Raise ridges into stone and snow with latitude-dependent treelines.
    alpine=np.clip((z-(2300-13*abs(la)))/1500,0,1)[:,:,None]
    snow=np.clip((z-(5000-42*abs(la)))/850,0,.8)[:,:,None]
    land=land*(1-.30*alpine)+np.array([168,161,142])*.30*alpine
    land=land*(1-snow)+np.array([232,235,220])*snow
    land += (hillshade + .58 * fine_shading(lo, la))[:, :, None]
    # Coarse and fine tone share a single northwest illumination.
    lum=land[:,:,0]*.30+land[:,:,1]*.53+land[:,:,2]*.17
    slope=lum-ndimage.gaussian_filter(lum,3.2)
    grain=brush_grain()
    forest=grain[1][(yy.astype(int)//2)%64,(xx.astype(int)//2)%128]
    rock_ink=grain[0][(yy.astype(int)//2)%64,(xx.astype(int)//2)%128]
    tropical=grain[2][(yy.astype(int)//2)%64,(xx.astype(int)//2)%128]
    canopy=np.where(abs(la)<22,tropical,forest)
    # Preserve broad sunlit faces and a clean green midtone at playing scale.
    light = np.tanh((lum - 162) / 77) * 46 + slope*.09
    pigment = np.array([173.,193.,128.]) + light[:,:,None]
    land = pigment + .38*(land-lum[:,:,None])
    land += (wood*canopy*1.6 + stone*rock_ink*.9)[:,:,None]
    land+=wood[:,:,None]*np.array([-22.,-11.,-13.],dtype="f")
    land+=dry[:,:,None]*np.array([29.,13.,-10.],dtype="f")
    # Wind ripples run through adjacent sand cells and fade into the underlying soil.
    phase=xx*.074+yy*.031+2.8*np.sin(yy*.019+np.sin(xx*.009))
    sand_light=np.maximum(0,np.cos(phase))**5-0.28
    land+=(dry*(4.5*sand_light))[:,:,None]
    land += stone[:,:,None]*np.array([12.,2.,18.]) + local(hill_light)[:,:,None]
    if world:
        river=sample(rivers,v*rivers.shape[0],u*rivers.shape[1]).astype("f")/255
        # Geographic watercourses without a movement edge are valley relief.
        # Reserve blue ink on the tactical board for a river the engine charges.
        valley=(river*np.clip(shore/2,0,1))[:,:,None]
        land+=valley*np.array([-8.,-5.,-3.],dtype="f")
    river_weight=(sample(streams,yy,xx).astype("f")/255*.82)[:,:,None]
    land=land*(1-river_weight)+np.array([53,132,168])*river_weight
    # Intertidal sand is a narrow asymmetric band. The shelf follows the same
    # coastline as the terrain, including small islands and navigable channels.
    beach=(np.exp(-((shore-.33)/.59)**2)*.50)[:,:,None]
    land=land*(1-beach)+np.array([214,203,157])*beach
    shelf=np.clip(np.exp(np.minimum(0,z)/390)*.64+near_coast*.36,0,1)
    bank=np.exp(-abs(shore)/1.1)*.64
    sea=np.empty_like(land)
    for ch,(deep,shallow,edge) in enumerate(((35,80,25),(101,163,23),(151,188,18))):
        sea[:,:,ch]=deep+(shallow-deep)*shelf+edge*bank
    sea_light=(np.sin(xx*.048+np.sin(yy*.019)*2.2)+np.sin(yy*.055+np.cos(xx*.012)*1.8))*.55
    # Fibres and intermittent parallel sounding strokes share world coordinates.
    phase = yy*.49 + np.sin(xx*.023+yy*.008)*2.3
    strokes = np.maximum(0,np.cos(phase))**9 * (1+np.sin(xx*.031+yy*.027))*.8
    paper = grain[0][yy.astype(int)%64,xx.astype(int)%128] * .75
    sea += (sea_light + paper - strokes)[:,:,None]
    alpha=np.clip(shore*2.4+.5,0,1)[:,:,None]
    return Image.fromarray(np.uint8(np.clip(sea*(1-alpha)+land*alpha,0,255)))

def render_surface(folder,cells,edges,records,terrain_definitions,overview=None,projection=None,excluded_tiles=None):
    folder.mkdir(parents=True,exist_ok=False)
    layers=plate_geometry(cells,projection)
    height,width=layers[0].shape
    # The Android political wash uses the same coast as the printed plate.
    yy,xx=np.indices((height*2,width*2),dtype="f")
    shore=sample(layers[2],yy/2,xx/2)
    alpha=Image.fromarray(np.uint8(255*np.clip(shore*2.4+.5,0,1)))
    mask=Image.new("LA",alpha.size,(255,0))
    mask.putalpha(alpha)
    mask.save(folder/"land-mask.png",optimize=True)
    # Place a building's foot on the same land pixels as the printed shore. Ports
    # keep their original water cell for selection and ship recruitment.
    solid = np.asarray(alpha) >= 224
    inland = ndimage.distance_transform_edt(solid) >= 3
    _, nearest = ndimage.distance_transform_edt(~inland, return_indices=True)
    shore_gy, shore_gx = np.gradient(shore.astype("f"))
    rows, columns = cells.shape
    anchors = {}
    excluded_set = set(excluded_tiles) if excluded_tiles else set()
    excluded_centers = []
    import math
    for row in range(rows):
        for col in range(columns):
            tid = row * columns + col
            px = (64*col - (32 if row%2 == 0 else 0) + 64)//2
            py = ((row-1)*54 + 90)//2
            sy, sx = nearest[:,py,px]
            dx, dy = int(sx-px)*2, int(sy-py)*2
            if (dx or dy) and dx*dx+dy*dy <= 128*128:
                dist = math.hypot(dx, dy)
                nx_m = int(round((-dx / dist) * 1000))
                ny_m = int(round((-dy / dist) * 1000))
                anchors[str(tid)] = [dx, dy, nx_m, ny_m]
            else:
                dx = dy = 0
                if tid in excluded_set:
                    gx, gy = float(-shore_gx[py, px]), float(-shore_gy[py, px])
                    glen = math.hypot(gx, gy)
                    if glen > 0.01 and abs(float(shore[py, px])) < 14.0:
                        anchors[str(tid)] = [0, 0, int(round((gx / glen) * 1000)), int(round((gy / glen) * 1000))]
            if tid in excluded_set:
                excluded_centers.append((64*col + 32 + 32*(row%2) + dx, 54*row + 36 + dy))
    (folder/"structure-anchors.json").write_text(json.dumps(anchors,separators=(",",":")),encoding="ascii")
    terrain_print = PrintedTerrain(records,SCALE/4,alpha,terrain_definitions,excluded_centers=excluded_centers)
    streams=np.asarray(stream_mask(edges,width,height,SCALE))
    sw,sh=width*SCALE,height*SCALE
    small=Image.new("RGB",(width*2,height*2)) if overview else None
    for y in range(0,sh,CHUNK):
        for x in range(0,sw,CHUNK):
            w,h=min(CHUNK,sw-x),min(CHUNK,sh-y)
            # Include neighbours in local convolution at texture boundaries.
            margin=12
            tile=colour_tile(layers,streams,x-margin,y-margin,w+2*margin,h+2*margin,cells.shape[1] not in (79,55))
            tile=tile.crop((margin,margin,margin+w,margin+h))
            terrain_print.paint(tile,x,y)
            tile.save(folder/f"{x//CHUNK}-{y//CHUNK}.jpg",quality=88,subsampling=0)
            if small:
                small.paste(tile.resize((w//3,h//3),Image.Resampling.LANCZOS),(x//3,y//3))
    if small:small.save(overview)
    (folder/"index.json").write_text(json.dumps(dict(width=sw,height=sh,step=CHUNK,worldPerPixel=4/SCALE)))

def classic_surface(mapfile,folder,terrain_definitions):
    data=mapfile.read_bytes()
    _,_,columns,rows=struct.unpack_from("<4i",data)
    cells=np.frombuffer(data[16:],dtype=np.uint8).reshape(rows,columns,12)
    kind=np.where((cells[:,:,0]==0)&(cells[:,:,4]>=2)&(cells[:,:,4]<=9),cells[:,:,4],cells[:,:,0])
    render_surface(folder,kind,cells[:,:,8],cells,terrain_definitions)

