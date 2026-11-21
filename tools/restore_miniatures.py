"""Restore each original painted part in isolation. Native atlas coordinates remain in original pixels."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

from PIL import Image
from presentation_assets import atlas

ROOT = Path(__file__).resolve().parents[1]/"artwork/miniatures"
MODEL = "realesr-animevideov3"
PADDING = 12

def digest(file):
    return hashlib.sha256(file.read_bytes()).hexdigest()

def package(source,target,metadata,record):
    manifest=json.loads((ROOT/"index.json").read_text(encoding="utf8"))
    for name,entry in manifest["atlases"].items():
        for ext in ("png","xml"):
            original=source/(name+"."+ext)
            if digest(original)!=entry["source_"+ext]:
                raise ValueError("Restored atlas expects a different original: "+str(original))
            record(original)
        art=ROOT/(name+".png")
        if digest(art)!=entry["sha256"]: raise ValueError("Damaged restored atlas: "+name)
        shutil.copyfile(art,target/art.name)
    metadata["atlasDensity"]={name:item["density"] for name,item in manifest["atlases"].items()}

def restore(source,name,tool,models,density,work):
    import numpy as np
    from scipy import ndimage
    with Image.open(source/(name+".png")) as f: original=f.convert("RGBA")
    boxes=sorted({tuple(v[:4]) for v in atlas(source,name).values()},key=lambda r:(-r[3],-r[2],r[1],r[0]))
    fitted=[]
    limit=max(768,max(w for x,y,w,h in boxes)+2*PADDING)
    x=y=shelf=0
    for rect in boxes:
        left,top,width,height=rect
        if not width or not height: continue
        w,h=width+2*PADDING,height+2*PADDING
        if x+w>limit: x=0;y+=shelf;shelf=0
        fitted.append((rect,x,y))
        shelf=max(shelf,h);x+=w
    sheet=Image.new("RGB",(limit,y+shelf),(122,123,106))
    for (left,top,width,height),x,y in fitted:
        raw=np.array(original.crop((left,top,left+width,top+height)))
        opaque=raw[:,:,3]>24
        if not opaque.any():continue
        iy,ix=ndimage.distance_transform_edt(~opaque,return_distances=False,return_indices=True)
        padded=np.pad(raw[iy,ix,:3],((PADDING,PADDING),(PADDING,PADDING),(0,0)),mode="edge")
        sheet.paste(Image.fromarray(padded),(x,y))
    source_sheet=work/"input.png";out=work/"output.png"
    sheet.save(source_sheet)
    run=subprocess.run([str(tool),"-i",str(source_sheet),"-o",str(out),"-n",MODEL,"-m",str(models),
                        "-s","4","-t","128","-j","1:1:1"],capture_output=True,timeout=300)
    if run.returncode or not out.is_file():raise RuntimeError(run.stderr.decode(errors="replace")[-2500:])
    output=Image.new("RGBA",(original.width*density,original.height*density))
    with Image.open(out) as res:
        if res.size!=(sheet.width*4,sheet.height*4):raise ValueError("Unexpected restored dimensions")
        for (left,top,width,height),x,y in fitted:
            ox,oy=(x+PADDING)*4,(y+PADDING)*4
            part=res.crop((ox,oy,ox+width*4,oy+height*4)).resize((width*density,height*density),Image.Resampling.LANCZOS)
            alpha=original.getchannel("A").crop((left,top,left+width,top+height))
            part.putalpha(alpha.resize(part.size,Image.Resampling.LANCZOS))
            output.paste(part,(left*density,top*density))
    out.unlink()
    dst=ROOT/(name+".png")
    output.save(dst,compress_level=7)
    return dict(density=density,parts=len(boxes),source_png=digest(source/(name+".png")),
                source_xml=digest(source/(name+".xml")),sha256=digest(dst))

if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for arg in ("source","tool","models","scratch"):parser.add_argument(arg,type=Path)
    p=parser.parse_args()
    ROOT.mkdir(parents=True,exist_ok=True)
    names=[f.stem for f in sorted(p.source.glob("army_*.png")) if (p.source/(f.stem+".bin")).is_file()]
    entries={}
    old_manifest = ROOT/"index.json"
    weights = {f.name:digest(f) for f in sorted(p.models.glob("*-x4.*"))}
    previous = json.loads(old_manifest.read_text()) if old_manifest.exists() else {}
    reusable = previous.get("atlases",{}) if previous.get("weights")==weights and previous.get("tool_sha256")==digest(p.tool) else {}
    with TemporaryDirectory(dir=p.scratch) as temp:
        for name in names+["tiles","buildings","commandermark","eff","image_ui","image_recruit","image_recruit2","image_recruit3","image_complete_hd"]:
            entry = reusable.get(name)
            if entry and (ROOT/(name+".png")).is_file() and digest(ROOT/(name+".png"))==entry["sha256"] and all(digest(p.source/(name+"."+ext))==entry["source_"+ext] for ext in ("xml","png")):
                entries[name] = entry
                continue
            entries[name]=restore(p.source,name,p.tool.resolve(),p.models.resolve(),3 if name in names else 2,Path(temp))
            print(name,entries[name]["parts"],flush=True)
    manifest=dict(model=MODEL,scale=4,tool_sha256=digest(p.tool),
                  weights={f.name:digest(f) for f in sorted(p.models.glob("*-x4.*"))},atlases=entries)
    (ROOT/"index.json").write_text(json.dumps(manifest,indent=2)+"\n",encoding="utf8")

