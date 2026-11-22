"""Open controlled coastal saves in the installed Android game and capture each formation."""
import argparse
import csv
import json
import re
import struct
from pathlib import Path

from android_scene_device import SceneDevice


def review(serial, apk, saves, evidence, countries, inspect):
    device=SceneDevice(serial)
    identity=device.prepare(apk)
    adb=device.adb
    def await_control(predicate):
        for label,node in device.window():
            if label and predicate(label) and node.get("enabled")=="true": return label,node
        raise RuntimeError(f"Expected inspection control missing in {folder}")
    def press(predicate):
        _,node=await_control(predicate)
        l,t,r,b=map(int,re.findall(r"-?\d+",node.get("bounds")))
        adb("shell","input","tap",(l+r)//2,(t+b)//2)

    with (saves/"cells.csv").open(encoding="utf8") as stream:
        cells = list(csv.DictReader(stream))
    for country in countries:
        folder = evidence/country
        folder.mkdir(parents=True,exist_ok=True)
        slot=device.stage(saves/(country+".ew4save"))
        device.show(slot)
        controls=dict(device.window())
        banner=next((s for s in controls if s and "玩家回合" in s),None)
        if banner is None: raise RuntimeError(f"No player board for {country}")
        positions = {}
        for row in (row for row in cells if row["country"]==country):
            label = next((s for s in controls if s and s.startswith("地块 "+row["tile"]+" ") and "兵力 " in s),None)
            if not label:
                raise RuntimeError(f"{country} type {row['type']} absent from visible board at {row['tile']}")
            owner=re.search(r"国家 (\d+)\b",label)
            if not owner or owner[1]!=row["seat"]:
                raise RuntimeError(f"Wrong campaign for {country}: {banner}, {label}")
            positions[row["type"]] = {"tile":row["tile"],"label":label,"bounds":list(map(int,re.findall(r"-?\d+",controls[label].get("bounds"))))}
        if len(positions)!=23:
            raise RuntimeError("Incomplete review save for "+country)
        (folder/"board.png").write_bytes(adb("exec-out","screencap","-p"))
        (folder/"visible.json").write_text(json.dumps({"apk":identity,"country":country,"banner":banner,"units":positions},ensure_ascii=False),encoding="utf8")
        for role in inspect:
            tile = positions[str(role)]["tile"]
            press(lambda label: label.startswith("地块 "+tile+" "))
            press(lambda label: label=="部队信息")
            _,detail = await_control(lambda label: label.startswith("攻击 ") and "兵力上限 " in label)
            l,t,r,b = map(int,re.findall(r"-?\d+",detail.get("bounds")))
            # Sample the body inside the inspection card. This panel has an
            # identical backdrop across nations, independent of map ownership.
            dx,dy = (r-l)/325,(b-t)/155
            raw=adb("exec-out","screencap")
            width,height,fmt=struct.unpack_from("<3I",raw)
            start=len(raw)-width*height*4
            if start not in (12,16) or fmt not in (1,2):
                raise RuntimeError("Unexpected device pixel format")
            sample=bytearray()
            for row in range(48):
                y=int(t+(8+(row+.5)*46/48)*dy)
                for col in range(48):
                    x=int(l+(7+(col+.5)*64/48)*dx)
                    pixel=start+4*(y*width+x)
                    sample.extend(raw[pixel:pixel+3])
            (folder/f"unit-{role}.rgb").write_bytes(sample)
            (folder/f"unit-{role}.png").write_bytes(adb("exec-out","screencap","-p"))
            press(lambda label: label=="关闭部队信息")
        print(country,len(positions),flush=True)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("serial")
    for name in ("apk","saves","evidence"):
        parser.add_argument(name,type=Path)
    parser.add_argument("countries",nargs="+")
    parser.add_argument("--inspect",nargs="+",type=int,default=[])
    args=parser.parse_args()
    review(args.serial,args.apk,args.saves,args.evidence,args.countries,args.inspect)
