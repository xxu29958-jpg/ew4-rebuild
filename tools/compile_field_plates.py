"""Trace the transparent 4x3 commissioned sheets and rasterize their paths for the battlefield."""
from io import BytesIO
from pathlib import Path
from tempfile import TemporaryDirectory
import argparse
from xml.etree import ElementTree as ET

import numpy as np
from PIL import Image
from scipy import ndimage
import resvg_py
import vtracer
from settlement_footprint import soften_foundation

PLATES = {
    "commands": tuple("city stable factory dock generals training buildupgrade builddefense buildfortress items info shop bar trade buyship operations".split()),
    "city_stages": tuple("level_"+str(level) for level in range(1,7)),
    "outskirts": ("slate_cottages", "tiled_crofts", "clapboard", "kampong", "orchard", "croplands",
                  "timber_yard", "paddock", "jetty", "quay", "earthwork", "hedgerow"),
    "woods": ("oak","oak_tall","ash","poplar","fir","pine_pair","spruce","larch","fan_palm","coconut","banyan","mangrove"),
    "landmarks": ("paris","london","vienna","petersburg","madrid","hague","new_england","ottoman","qing","maratha","kasbah","java"),
    "capitals": (None,"ottawa","market_square","cairo",None,None,None,"rome",
                 "berlin","moscow","istanbul","washington"),
}
ROOT=Path(__file__).resolve().parents[1]/"artwork/campaign-field"

def trace(sheet,index,destination,temp, detached=False, rows=3, size=(370,350), columns=4):
    col,row=index%columns,index//columns
    bounds=(round(col*sheet.width/columns),round(row*sheet.height/rows),
            round((col+1)*sheet.width/columns),round((row+1)*sheet.height/rows))
    im=sheet.crop(bounds).convert("RGBA")
    rgba=np.asarray(im).copy()
    alpha=rgba[:,:,3]
    if np.percentile(alpha, 10)>70 and np.percentile(alpha,90)>235:
        # Semi-transparent studio matte, separated from the opaque painted subject.
        alpha=np.uint8(np.clip((alpha.astype(float)-182)/44,0,1)*255)
    labels,count=ndimage.label(alpha>56)
    if not count: raise ValueError("Missing subject in "+destination.name)
    sizes=np.bincount(labels.ravel()); sizes[0]=0
    if detached:
        main=(labels!=0) & (sizes[labels]>=max(20, sizes.max()*.0015))
    else:
        main=labels==sizes.argmax()
    support=ndimage.binary_dilation(main,iterations=3)
    rgba[:,:,3]=np.where(support,alpha,0)
    art=Image.fromarray(rgba)
    art=art.crop(art.getchannel("A").getbbox())
    art.thumbnail(size,Image.Resampling.LANCZOS)
    raster=temp/"colour.png"
    rgb=art.convert("RGB").quantize(colors=112,method=Image.Quantize.MEDIANCUT).convert("RGB")
    alpha=np.asarray(art.getchannel("A"))>=100
    source_colours=np.unique(np.asarray(rgb)[alpha].reshape(-1,3),axis=0).astype(float)
    rgb.paste((0,255,255),mask=Image.fromarray(np.uint8(~alpha)*255))
    rgb.save(raster)
    vtracer.convert_image_to_svg_py(str(raster),str(destination),colormode="color",
        hierarchical="cutout",mode="spline",filter_speckle=2,color_precision=7,
        layer_difference=5,path_precision=2)
    # An explicit, unique flat matte avoids transparent-palette key collisions.
    ET.register_namespace("","http://www.w3.org/2000/svg")
    root=ET.parse(destination).getroot()
    for path in list(root):
        colour=path.get("fill","").upper()
        if len(colour)==7 and int(colour[1:3],16)<45 and min(int(colour[3:5],16),int(colour[5:7],16))>206:
            root.remove(path)
        elif len(colour)==7:
            traced=np.array([int(colour[i:i+2],16) for i in (1,3,5)])
            distances=np.linalg.norm(source_colours-traced,axis=1)
            nearest=distances.argmin()
            if distances[nearest]>24:
                red,green,blue=source_colours[nearest].astype(int)
                path.set("fill",f"#{red:02X}{green:02X}{blue:02X}")
    ET.ElementTree(root).write(destination,encoding="utf-8",xml_declaration=True)
    result=Image.open(BytesIO(resvg_py.svg_to_bytes(svg_path=str(destination)))).convert("RGBA")
    delta=np.abs(np.asarray(result,dtype=float)[:,:,:3]-np.asarray(art,dtype=float)[:,:,:3])
    inside=ndimage.binary_erosion(alpha,iterations=2)
    rendered_alpha=np.asarray(result)[:,:,3]>=128
    outside=~ndimage.binary_dilation(alpha,iterations=2)
    if (delta[inside].mean()>27 or np.mean(~rendered_alpha[inside])>.05 or
            np.count_nonzero(rendered_alpha & outside)>max(8,int(alpha.sum()*.008))):
        raise ValueError(f"Vector colours or silhouette diverged at {destination.name}: {delta[inside].mean():.1f}")

def compile_plate(group,source=None):
    directory=ROOT/group
    directory.mkdir(parents=True,exist_ok=True)
    cell=160 if group=="commands" else 256 if group=="woods" else 384
    atlas=Image.new("RGBA",(cell*4,cell*((len(PLATES[group])+3)//4)))
    with TemporaryDirectory() as tmp:
        if source:
            with Image.open(source) as sheet:
                for index,name in enumerate(PLATES[group]):
                    if name is None: continue
                    trace(sheet,index,directory/(name+".svg"),Path(tmp),detached=group=="outskirts",
                          size=(148,148) if group=="commands" else (245,245) if group=="woods" else (370,350),
                          columns=3 if group=="city_stages" else 4, rows=2 if group=="city_stages" else 4 if group=="commands" else 3)
        for index,name in enumerate(PLATES[group]):
            if name is None: continue
            image=Image.open(BytesIO(resvg_py.svg_to_bytes(svg_path=str(directory/(name+".svg"))))).convert("RGBA")
            if group in ("capitals","landmarks","city_stages"):
                scale=(cell-10)/max(image.size)
                image=image.resize((max(1,round(image.width*scale)),max(1,round(image.height*scale))),Image.Resampling.LANCZOS)
            else:
                image.thumbnail((cell-10,cell-10),Image.Resampling.LANCZOS)
            if group not in ("woods","commands"):
                image=soften_foundation(image,open_ground=group=="outskirts",waterfront=name in ("java","hague","jetty","quay"))
            top=(cell-image.height)//2 if group=="commands" else cell-5-image.height
            atlas.alpha_composite(image,(index%4*cell+(cell-image.width)//2,index//4*cell+top))
    atlas.save(ROOT/(group+".png"),optimize=True)

if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("group",choices=PLATES)
    parser.add_argument("--sheet",type=Path)
    args=parser.parse_args()
    compile_plate(args.group,args.sheet)

