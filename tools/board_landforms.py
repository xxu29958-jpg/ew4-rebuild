"""Paint the original terrain records onto continuous land. No markers on the water."""
from functools import lru_cache
from pathlib import Path
import random

import numpy as np
from PIL import Image, ImageChops
from scipy import ndimage

ART = Path(__file__).resolve().parents[1]/"artwork"

@lru_cache(maxsize=32)
def brush(kind, variant):
    painted_tree=kind<7 and variant!=3
    if painted_tree:
        column=2 if kind==5 else 1 if kind in (3,6) else 0
        with Image.open(ART/"field/plates.png") as sheet:
            im=sheet.crop((256*column,768,256*(column+1),1024))
    elif kind == 9:
        with Image.open(ART/"field/plates.png") as sheet:
            im=sheet.crop((768,768,1024,1024))
    else:
        with Image.open(ART/"campaign-field/woods.png") as sheet:
            family = 8 if kind==5 else 4 if kind in (3,6) else 0
            index = family + variant%4
            left,top = index%4*256,index//4*256
            im = sheet.crop((left,top,left+256,top+256))
    im = im.crop(im.getchannel("A").getbbox())
    rgba = np.asarray(im).astype("f")
    lum = rgba[:,:,:3] @ np.array([.30,.57,.13],dtype="f")
    alpha = rgba[:,:,3]/255
    h,w = alpha.shape
    yy,xx = np.indices((h,w),dtype="f")
    edge = np.minimum(np.minimum(xx,w-1-xx),np.minimum(yy,h-1-yy))
    distance = ndimage.distance_transform_edt(alpha>.43)
    if kind < 7:
        alpha *= np.clip(distance/2.5,0,1)
        # Let the existing soil show between the trunks and under the canopy.
        alpha *= np.clip((h-yy)/(h*.19),0,1)
        lum = np.clip((lum-58)/151,0,1)
        low, high = (43,84,53),(166,190,101)
        opacity = .91
    else:
        alpha *= np.clip(edge/(w*.05),0,1)*np.clip(distance/4,0,1)
        alpha *= np.clip((h-yy)/(h*.23),0,1)
        lum = np.clip((lum-54)/159,0,1)
        low, high = (83,99,108),(234,233,203)
        opacity = .96
    rgb = np.array(low)+(np.array(high)-np.array(low))*lum[:,:,None]
    rgba[:,:,:3] = rgb; rgba[:,:,3] = 255*opacity*alpha
    if kind==9:
        rgba[:,:,:3]=.32*rgb+.68*np.asarray(im)[:,:,:3]
    if kind < 7:
        # Retain the species' native hue around the shared paper-and-ink values.
        native_weight=.84 if painted_tree else .48
        rgba[:,:,:3] = (1-native_weight)*rgb+native_weight*np.asarray(im)[:,:,:3]
    im = Image.fromarray(np.uint8(rgba))
    return im

@lru_cache(maxsize=700)
def stamp(kind, variant, width):
    image=brush(kind,variant)
    height=round(width*image.height/image.width)
    if kind<7 and height>width*1.65:
        width=round(width*1.65*image.width/image.height)
        height=round(width*image.height/image.width)
    return image.resize((width,max(1,height)),Image.Resampling.LANCZOS)

class PrintedTerrain:
    def __init__(self, records, pixels_per_world_unit, shore, terrain_definitions, excluded_centers=(), exclusion_radius=28.0):
        from xml.etree import ElementTree
        density = [[int(v.get("n","1")) for v in terrain] for terrain in ElementTree.parse(terrain_definitions).getroot()]
        self.shore = shore
        self.buckets = {}
        self.scale = pixels_per_world_unit
        self.exclusion_radius2 = exclusion_radius * exclusion_radius
        self.excl_bins = {}
        for ex, ey in excluded_centers:
            bx, by = int(ex // 64), int(ey // 64)
            self.excl_bins.setdefault((bx, by), []).append((ex, ey))
        rows,cols=records.shape[:2]
        for row in range(rows):
            for col in range(cols):
                tile=records[row,col]
                if tile[0]==1: continue
                for slot in (0,4):
                    kind=int(tile[slot])
                    if kind not in (3,4,5,6,9): continue
                    dx,dy=(int(v) if int(v)<128 else int(v)-256 for v in tile[slot+2:slot+4])
                    x=64*col+32+32*(row%2)+dx
                    y=54*row+36+dy
                    rng=random.Random((row*cols+col)*5689+slot*17+int(tile[slot+1]))
                    if kind==9:
                        sx, sy = x+rng.uniform(-6,6), y+rng.uniform(12,20)
                        if not self._excluded(sx, sy - 6):
                            self.add(kind,rng.randrange(6),sx,sy,rng.randrange(53,83))
                    else:
                        original_count = density[kind][int(tile[slot+1])]
                        # Each vignette is a stand of trees drawn in plan. Keep the
                        # canopy below the surrounding rooftops and leave clearings.
                        count = 1 + (original_count+1)//2 + rng.randrange(2)
                        centres=[(rng.uniform(-17,17),rng.uniform(-13,13)) for _ in range(2)]
                        for i in range(count):
                            cx,cy=centres[i%2]
                            ox,oy=cx+rng.gauss(0,8),cy+rng.gauss(0,6)
                            if abs(oy)>18 and abs(ox)>(36-abs(oy))*1.7: continue
                            sx, sy = x+ox, y+oy+6
                            if self._excluded(sx, sy - 4): continue
                            self.add(kind,rng.randrange(4),sx,sy,rng.randrange(27,38))
        for entries in self.buckets.values(): entries.sort(key=lambda v:v[1]+v[2].height)

    def _excluded(self, wx, wy):
        if not self.excl_bins:
            return False
        bx, by = int(wx // 64), int(wy // 64)
        r2 = self.exclusion_radius2
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                for ex, ey in self.excl_bins.get((bx + dx, by + dy), ()):
                    if (wx - ex) ** 2 + (wy - ey) ** 2 < r2:
                        return True
        return False

    def add(self,kind,variant,x,foot,width):
        image=stamp(kind,variant,round(width*self.scale))
        left=round(x*self.scale)-image.width//2
        top=round(foot*self.scale)-image.height
        for by in range(top//768,(top+image.height-1)//768+1):
            for bx in range(left//768,(left+image.width-1)//768+1):
                self.buckets.setdefault((bx,by),[]).append((left,top,image))

    def paint(self,tile,x,y):
        entries = self.buckets.get((x//768,y//768),())
        if not entries: return
        layer=Image.new("RGBA",tile.size)
        for left,top,image in entries: layer.alpha_composite(image,(left-x,top-y))
        factor=1/(self.scale*2)
        shore=self.shore.transform(tile.size,Image.Transform.AFFINE,
            (factor,0,x*factor,0,factor,y*factor),Image.Resampling.BILINEAR)
        mask=ImageChops.multiply(shore,layer.getchannel("A"))
        tile.paste(layer,(0,0),mask)

