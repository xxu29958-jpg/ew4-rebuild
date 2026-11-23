"""Verify France's production, transport and receipt from the signed game's rules and renderer."""
import argparse
import csv
import subprocess
import tempfile
import time
import re
from pathlib import Path
from android_scene_device import SceneDevice


def read_chain(folder):
    with (folder/"observations.tsv").open(encoding="utf8") as stream:
        frames={row["frame"]:{k:int(v) for k,v in row.items() if k!="frame"} for row in csv.DictReader(stream,delimiter="\t")}
    expected={"opening":(1,0,0,0),"ordered":(1,0,0,0),"stocked":(2,0,0,1),
              "dispatched":(2,0,1,0),"approaching":(4,0,1,0),"equipped":(5,1,0,0)}
    original=frames["opening"]
    for label,values in expected.items():
        row=frames[label]
        if tuple(row[k] for k in ("round","equipment","in_transit","stock"))!=values or row["tile"]!=6797 or not row["identity"] or row["identity"]!=original["identity"]:
            raise ValueError(f"Broken production or recipient chain at {label}: {row}")
    if (original["money"]-frames["ordered"]["money"],original["industry"]-frames["ordered"]["industry"])!=(22,14):
        raise ValueError("The workshop did not charge the actual French treasury exactly once")


def verify(device,folder,out,host,assets):
    out.mkdir(parents=True,exist_ok=True)
    def show_report(slot,round_number,expected,cold=False):
        device.show(slot,cold=cold)
        board=device.window()
        device.control(f"第 {round_number} 回合 法国 ",board)
        device.tap("地块 6797 ",board)
        device.tap("城市军需与部队配发")
        return device.control(expected)[0]
    transit=device.stage(folder/"approaching.ew4save")
    show_report(transit,4,"骑炮牵引 运输中")
    device.screenshot(out/"on-route.png")
    device.adb("shell","input","keyevent","KEYCODE_BACK")
    received=device.stage(folder/"equipped.ew4save")
    show_report(received,5,"装备 骑炮牵引")
    device.screenshot(out/"equipped.png")
    device.adb("shell","input","keyevent","KEYCODE_BACK")
    device.tap("暂停");device.tap("保存");device.control("已保存")
    device.save(received,out/"saved.ew4save")
    show_report(received,5,"装备 骑炮牵引",cold=True)
    device.save(received,out/"restored.ew4save")
    for before,after in ((folder/"equipped.ew4save",out/"saved.ew4save"),(out/"saved.ew4save",out/"restored.ew4save")):
        subprocess.run([str(host),"compare-world-saves",str(assets),str(before),str(after)],check=True)
    print("France: convoy, equipped battery and cold-restored state verified")


def verify_shot(device,folder,out,host,assets):
    out.mkdir(parents=True,exist_ok=True)
    before=device.stage(folder/"ordered.ew4save")
    device.show(before)
    device.tap("地块 6797 ")
    target="地块 6799 "
    selected=device.window()
    if "可攻击" not in device.control(target,selected)[0]: raise RuntimeError("The actual artillery command is unavailable")
    process=device.adb("shell","pidof","org.ew4.rebuild").decode().strip()
    def presentation():
        return device.adb("logcat","--pid",process,"-d","-s","EW4Presentation:I").decode(errors="replace")
    prior=set(presentation().splitlines())
    device.tap(target,selected)
    deadline=time.monotonic()+30
    attack=None
    while time.monotonic()<deadline:
        events="\n".join(line for line in presentation().splitlines() if line not in prior)
        attack=re.search(r'"sequence":(\d+),"kind":"attack","source":6797,"target":6799',events)
        if attack and re.search(r"finished sequence="+attack[1]+r"\b",events):break
        time.sleep(.3)
    else:
        raise RuntimeError("The newly submitted artillery command did not finish its animation")
    if not attack or any(f"{kind} sequence={attack[1]} " not in events for kind in ("projectile","impact")):
        raise RuntimeError("The submitted shot did not draw its projectile and impact")
    (out/"artillery.log").write_text(events,encoding="utf8")
    device.save(before,out/"shot.ew4save")
    subprocess.run([str(host),"compare-world-command",str(assets),str(folder/"ordered.ew4save"),str(out/"shot.ew4save"),"attack","6797","6799"],check=True)
    print("France: submitted artillery command, rendered projectile and impact, full result and battle, platform and strategy RNG streams verified")


def replay_arrival(folder,host,assets):
    recipe=Path(__file__).parent/"scenes"/"receive-carriage.txt"
    with tempfile.TemporaryDirectory() as out:
        subprocess.run([str(host),"resume-world-scene",str(assets),str(folder/"approaching.ew4save"),str(recipe),out],check=True)
        if (Path(out)/"equipped.ew4save").read_bytes()!=(folder/"equipped.ew4save").read_bytes():
            raise ValueError("Replaying from the saved fourth round changed the fifth-round position")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkpoints",type=Path)
    parser.add_argument("--device",nargs=5,metavar=("SERIAL","APK","OUTPUT","HEADLESS","ASSETS"))
    parser.add_argument("--part",choices=("equipment","shot","all"),default="all")
    parser.add_argument("--replay",nargs=2,metavar=("HEADLESS","ASSETS"))
    args=parser.parse_args()
    if args.replay or args.part!="shot":read_chain(args.checkpoints)
    if args.replay: replay_arrival(args.checkpoints,*args.replay)
    if args.device:
        serial,apk,out,host,assets=args.device
        device=SceneDevice(serial)
        device.prepare(Path(apk))
        inputs=(args.checkpoints,Path(out),Path(host),Path(assets))
        if args.part!="shot":verify(device,*inputs)
        if args.part=="all":device.adb("shell","input","keyevent","KEYCODE_BACK")
        if args.part!="equipment":verify_shot(device,*inputs)
