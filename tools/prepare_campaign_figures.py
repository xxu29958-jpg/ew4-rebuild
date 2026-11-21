"""Normalize a two-country, four-pose transparent plate for the Android board."""
import argparse
import json
from pathlib import Path

from PIL import Image


CELL = 224
FOOT = (82, 213)
OUTPUT = Path(__file__).resolve().parents[1] / "artwork/campaign-field/figures"


def prepare(sheet, countries):
    image = Image.open(sheet).convert("RGBA")
    width, height = image.size
    OUTPUT.mkdir(parents=True, exist_ok=True)
    for row, country in enumerate(countries):
        poses = []
        for col in range(4):
            frame = image.crop((round(col*width/4),round(row*height/2),
                                round((col+1)*width/4),round((row+1)*height/2)))
            alpha = frame.getchannel("A").point(lambda a: 0 if a < 19 else a)
            bounds = alpha.point(lambda a: 255 if a >= 80 else 0).getbbox()
            if not bounds:
                raise ValueError(f"{country} pose {col} is empty")
            frame.putalpha(alpha)
            frame = frame.crop(bounds)
            ankles = frame.getchannel("A").crop((0,round(frame.height*.93),frame.width,frame.height))
            feet = ankles.point(lambda a: 255 if a >= 96 else 0).getbbox()
            if not feet:
                raise ValueError(f"{country} pose {col} has no foot anchor")
            poses.append((frame, (feet[0]+feet[2])*.5))
        scale = min(184 / poses[0][0].height, *(min(79/max(1,x),137/max(1,im.width-x),
                    210/im.height) for im,x in poses))
        sheet_out = Image.new("RGBA",(CELL*4,CELL))
        rectangles = []
        for index,(frame,x) in enumerate(poses):
            sprite = frame.resize((round(frame.width*scale),round(frame.height*scale)),Image.Resampling.LANCZOS)
            l,t = FOOT[0]-round(x*scale),FOOT[1]-sprite.height
            box = [l,t,l+sprite.width,t+sprite.height]
            if min(l,t)<0 or max(box[2:])>CELL:
                raise ValueError(f"Clipped {country} pose {index}: {box}")
            sheet_out.paste(sprite,(index*CELL+l,t))
            rectangles.append(box)
        # Right-facing firing pose. The tip is the furthest opaque point away from the shoulder.
        alpha = sprite.getchannel("A")
        muzzle = alpha.crop((max(0,sprite.width-3),0,sprite.width,sprite.height)).point(
            lambda a: 255 if a>80 else 0).getbbox()
        if not muzzle:
            raise ValueError(f"No visible muzzle in {country} firing pose")
        layout = {"poses":rectangles,"muzzle":[box[2]-1,t+(muzzle[1]+muzzle[3])/2]}
        sheet_out.save(OUTPUT/(country+".png"),optimize=True)
        (OUTPUT/(country+".json")).write_text(json.dumps(layout,separators=(",",":"))+"\n",encoding="ascii")


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sheet",type=Path)
    parser.add_argument("countries",nargs=2)
    args=parser.parse_args()
    prepare(args.sheet,args.countries)
