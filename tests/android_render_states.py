"""Observe fixed-camera battlefield pixels while only the unit or building under review changes."""
import argparse
import csv
import json
import re
import struct
from pathlib import Path
from android_scene_device import SceneDevice


def sample(device, bounds):
    raw=device.adb("exec-out","screencap")
    width,height,fmt=struct.unpack_from("<3I",raw)
    start=len(raw)-width*height*4
    if start not in (12,16) or fmt not in (1,2): raise ValueError("Unsupported device pixels")
    l,t,r,b=bounds
    # Above the tile center: the garrison or roof, excluding flags, HP badge and label.
    pixels=[]
    for y in range(48):
        iy=max(0,min(height-1,round(t+(b-t)*(-.03+.59*(y+.5)/48))))
        for x in range(64):
            ix=max(0,min(width-1,round(l+(r-l)*(.03+.94*(x+.5)/64))))
            i=start+4*(iy*width+ix);pixels.append(tuple(raw[i:i+3]))
    return pixels


def run(device,folder,out):
    out.mkdir(parents=True,exist_ok=True)
    with (folder/"states.tsv").open(encoding="utf8") as src: rows=list(csv.DictReader(src,delimiter="\t"))
    if not rows or len({row['tile'] for row in rows})!=1: raise ValueError("Expected one fixed map tile")
    samples={}; first=rows[0]; site=first['tile']; buildings=first['frame']=='town'
    if buildings:
        if [r['frame'] for r in rows]!=['town','upgraded-town'] or int(rows[1]['level'])!=int(first['level'])+1:
            raise ValueError("The actual construction upgrade did not advance one level")
    elif ([r['frame'] for r in rows]!=['full','depleted','replenished'] or first['hp']!=first['max'] or
          rows[-1]['hp']!=first['max'] or not 0<int(rows[1]['hp'])<int(first['max'])):
        raise ValueError("Expected full muster, a depleted garrison, then city replenishment")
    for row in rows:
        name=row['frame'];slot=device.stage(folder/(name+'.ew4save'));device.show(slot)
        label,node=device.control('地块 '+site+' ')
        cue=('建筑 '+row['level']+' 级') if buildings else ('兵力 '+row['hp']+'/'+row['max'])
        if cue not in label: raise ValueError(f"{name}: expected {cue} in {label}")
        bounds=list(map(int,re.findall(r"-?\d+",node.get("bounds"))));samples[name]=sample(device,bounds)
        device.screenshot(out/(name+'.png'))
    def difference(a,b):
        return sum(max(abs(x-y) for x,y in zip(p,q))>25 for p,q in zip(samples[a],samples[b]))/len(samples[a])
    changed=difference(first['frame'], rows[1]['frame']);result={'tile':site,'changed_fraction':changed}
    if changed<.018: raise ValueError(f"The unit or building stayed visually identical ({changed:.3f})")
    if not buildings:
        restored=difference('full','replenished');result['restored_difference']=restored
        if restored>changed/3: raise ValueError(f"Replenishment failed to restore the original formation: {result}")
    (out/'comparison.json').write_text(json.dumps(result),encoding='utf8');print(result)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('serial');parser.add_argument('apk',type=Path);parser.add_argument('saves',type=Path);parser.add_argument('output',type=Path)
    args=parser.parse_args();device=SceneDevice(args.serial);device.prepare(args.apk);run(device,args.saves,args.output)
