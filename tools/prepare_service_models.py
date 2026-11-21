"""Prepare a painted national forces plate for the Android world battlefield.

The game reads the resulting transparent sprites without a machine-learning dependency.
For plates with a painted background, pass a U2Net ONNX model for offline matting.
"""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image

CELL = 160
COLUMNS = 4
OUT = Path(__file__).resolve().parents[1] / "artwork" / "campaign-field" / "services"
NATIONAL = [0, 1, 2, 3, 4, 6, 7, 8, 10, 11, 12, 13, 14, 15, 16, 22]
SPECIAL = [5, 9, 17, None, 18, 19, 20, 21]


def matte_session(model, device):
    import onnxruntime as ort
    options = ort.SessionOptions()
    options.intra_op_num_threads = 3
    options.enable_mem_pattern = False
    providers = ["DmlExecutionProvider", "CPUExecutionProvider"] if device == "gpu" else ["CPUExecutionProvider"]
    return ort.InferenceSession(str(model), sess_options=options, providers=providers)


def remove_background(cell, session):
    rgb = cell.convert("RGB").resize((320, 320), Image.Resampling.LANCZOS)
    pixels = np.asarray(rgb, dtype=np.float32) / 255
    pixels = (pixels - np.array([.485,.456,.406], np.float32)) / np.array([.229,.224,.225], np.float32)
    tensor = pixels.transpose(2,0,1)[None]
    prob = session.run([session.get_outputs()[0].name], {session.get_inputs()[0].name: tensor})[0].squeeze()
    relative = (prob - prob.min()) / max(float(prob.max()-prob.min()), 1e-5)
    mask = Image.fromarray((255*np.clip((relative-.12)/.78,0,1)).astype("uint8")).resize(cell.size, Image.Resampling.LANCZOS)
    # Preserve fully transparent holes in the original rigging and clothing.
    alpha = np.minimum(np.asarray(mask), np.asarray(cell.getchannel("A")))
    cell.putalpha(Image.fromarray(alpha))


def grid_splits(alpha, count, vertical):
    # Allow a little drift in the arrangement rather than slicing off hats, plumes or hooves.
    occupancy = (alpha>96).mean(axis=0 if vertical else 1)
    span = len(occupancy)
    boundaries = [0]
    for index in range(1,count):
        middle = span*index/count
        low,high = int(middle-span/count*.12), int(middle+span/count*.12)
        choices = np.arange(low,high+1)
        penalty = abs(choices-middle)/(span/count)*.14
        boundaries.append(int(choices[np.argmin(occupancy[choices]+penalty)]))
    return boundaries + [span]


def prepare(args):
    source = Image.open(args.source).convert("RGBA")
    roles = SPECIAL if args.special else NATIONAL
    if args.ferries: roles=list(range(8))
    if args.navies: roles=[14,15,16,22]*4
    rows = len(roles)//COLUMNS
    alpha = np.asarray(source.getchannel("A"))
    has_alpha = float((alpha<30).mean())>.29 and float((alpha>195).mean())>.11
    if args.matte == "always": has_alpha=False
    if args.matte == "never": has_alpha=True
    if not has_alpha and args.model is None:
        raise ValueError("Opaque background requires the offline matte model: "+str(args.source))
    mask = None if has_alpha else matte_session(args.model,args.device)
    ys = grid_splits(alpha,rows,False) if has_alpha else [round(i*source.height/rows) for i in range(rows+1)]
    sheet = Image.new("RGBA",(CELL*COLUMNS,CELL*rows))
    layouts = {}
    with_boxes = json.loads(args.rectangles.read_text(encoding="utf8")) if args.rectangles else {}
    for row in range(rows):
        if args.navies:
            tag=args.navies[row]
            sheet=Image.open(OUT/(tag+".png")).convert("RGBA")
            layouts=json.loads((OUT/(tag+".json")).read_text(encoding="ascii"))
            sheet.paste((0,0,0,0),(0,3*CELL,4*CELL,4*CELL))
        row_alpha=alpha[ys[row]:ys[row+1],:]
        xs = grid_splits(row_alpha,COLUMNS,True) if has_alpha else [round(i*source.width/COLUMNS) for i in range(COLUMNS+1)]
        for col in range(COLUMNS):
            role=roles[row*COLUMNS+col]
            if role is None: continue
            if args.action and role>=14: continue
            crop = with_boxes.get(str(role), [xs[col],ys[row],xs[col+1],ys[row+1]])
            figure=source.crop(crop)
            if mask is not None: remove_background(figure,mask)
            a=np.asarray(figure.getchannel("A")).copy()
            # A detached smudge should not change the layout's bounding box.
            from scipy import ndimage
            labels,number=ndimage.label(a>35)
            sizes=np.bincount(labels.ravel(),minlength=number+1)
            sizes[0]=0
            keep=sizes>=max(12,int(sizes.max()*.003))
            a=np.where(keep[labels],a,0).astype("uint8")
            figure.putalpha(Image.fromarray(a))
            box=figure.getchannel("A").point(lambda x:255 if x>64 else 0).getbbox()
            if box is None or (box[2]-box[0])*(box[3]-box[1]) < figure.width*figure.height*.08:
                raise ValueError(f"{args.tag} role {role} has no usable cutout")
            figure=figure.crop(box)
            figure.thumbnail((CELL-8,CELL-8),Image.Resampling.LANCZOS)
            x=col*CELL+(CELL-figure.width)//2
            y=((3 if args.navies else row)+1)*CELL-4-figure.height
            sheet.paste(figure,(x,y))
            silhouette=np.asarray(figure.getchannel("A"))>110
            if 14<=role<=17:
                muzzle=(.72,.72)
            elif role==12:
                muzzle=(.68,.22)
            else:
                upper=silhouette[:max(1,round(figure.height*.76))]
                yy,xx=np.nonzero(upper)
                if not len(xx): raise ValueError(f"No foreground on {args.tag} role {role}")
                tip=xx>=xx.max()-2
                muzzle=(float(xx[tip].mean())/figure.width,float(yy[tip].mean())/figure.height)
            layouts[str(role)]=[x,y,figure.width,figure.height,round(muzzle[0],3),round(muzzle[1],3)]
        if args.navies:
            sheet.save(OUT/(tag+".png"),optimize=True)
            (OUT/(tag+".json")).write_text(json.dumps(layouts,separators=(",",":"))+"\n",encoding="ascii")
    if args.navies: return
    OUT.mkdir(parents=True,exist_ok=True)
    name=args.tag+("-field" if args.action else "")
    if args.action: sheet=sheet.crop((0,0,CELL*COLUMNS,3*CELL))
    sheet.save(OUT/(name+".png"),optimize=True)
    (OUT/(name+".json")).write_text(json.dumps(layouts,separators=(",",":"))+"\n",encoding="ascii")
    print(name, "native alpha" if has_alpha else "matted", f"{len(layouts)} formations",flush=True)


if __name__ == "__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("tag");p.add_argument("source",type=Path)
    p.add_argument("--special", action="store_true")
    p.add_argument("--ferries",action="store_true",help="Eight shallow-draft unrigged boat silhouettes")
    p.add_argument("--action",action="store_true")
    p.add_argument("--navies",nargs=4,metavar="COUNTRY",help="Replace four countries' fleet rows from one reviewed ship plate")
    p.add_argument("--model",type=Path)
    p.add_argument("--device",choices=("cpu","gpu"),default="cpu")
    p.add_argument("--matte",choices=("auto","never","always"),default="auto")
    p.add_argument("--rectangles",type=Path,help="Reviewed crop overrides for an irregular plate")
    prepare(p.parse_args())
