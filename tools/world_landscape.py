"""Resample Natural Earth's geographic hillshade into the two display projections."""
import math
from pathlib import Path
from PIL import Image, ImageChops


SHADING = Path(__file__).resolve().parents[1]/"assets_global/earth_shading_50m.jpg"


def sample_shading(size, longitude, latitude):
    width,height = size
    with Image.open(SHADING) as image:
        w,h = image.size
        xs = list(range(0,width,12))+[width]
        ys = list(range(0,height,12))+[height]
        us = [(longitude(x/width)+180)*w/360 for x in xs]
        vs = [(90-latitude(y/height))*h/180 for y in ys]
        mesh=[]
        for j in range(len(ys)-1):
            for i in range(len(xs)-1):
                left,right,top,bottom=us[i],us[i+1],vs[j],vs[j+1]
                mesh.append(((xs[i],ys[j],xs[i+1],ys[j+1]),(left,top,left,bottom,right,bottom,right,top)))
        return image.transform(size,Image.Transform.MESH,mesh,Image.Resampling.BICUBIC)


def shade_chart(chart,north,south):
    shade=sample_shading(chart.size,lambda u:u*360-180,
                         lambda v:math.degrees(math.atan(math.sinh(north-v*(north-south)))))
    light=shade.point(lambda p:max(0,min(255,128+round((p-206)*1.55))))
    return ImageChops.add(chart,light.convert("RGB"),offset=-128)

