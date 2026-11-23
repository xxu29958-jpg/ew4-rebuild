"""Move Nelson in the British 1805 opening, save, and cold-resume on a fresh AVD."""
from contextlib import contextmanager
import hashlib
import json
import re
import struct
import subprocess
import sys
import time
import xml.etree.ElementTree as ET
from pathlib import Path

from android_scene_device import SceneDevice

PACKAGE = "org.ew4.rebuild"
HUD = "第 1 回合 大不列颠 金币 260 工业 115 粮食 400 玩家回合"

@contextmanager
def capture_game_log(serial, evidence):
    avd=subprocess.check_output(["adb","-s",serial,"emu","avd","name"], timeout=30).decode().splitlines()
    if not avd or avd[0].strip() != "EW4_delivery":
        raise RuntimeError("This journey requires its disposable EW4_delivery AVD")
    evidence.mkdir(parents=True, exist_ok=True)
    with (evidence/"presentation-session.log").open("wb") as output:
        logging=subprocess.Popen(["adb","-s",serial,"logcat","-T","1","-v","threadtime","-s",
                                  "EW4Presentation","EW4Rebuild","EW4Art"],stdout=output)
        try:
            yield
        finally:
            logging.terminate()
            logging.wait(timeout=15)


def verify(serial, apk, evidence, *args, **options):
    with capture_game_log(serial,evidence):
        play_journey(serial,apk,evidence,*args,**options)


def play_journey(serial, apk, evidence, supply_journey=False, field_report=False, record_video=False, turning=False, expect_motion=False, development=False, arrival=False, animated=False, haiti=False, france_only=False, final_turn=False, cavalry=False, upgrade_to=None):
    def adb(*args):
        return subprocess.check_output(["adb", "-s", serial, *args], timeout=60)

    def game_events(process):
        # Read the live stream for this launch. A busy emulator can rotate a
        # small system ring before a screenshot or a save has been copied.
        lines=(evidence/"presentation-session.log").read_text(encoding="utf8",errors="replace").splitlines()
        selected=[]
        for line in lines:
            fields=line.split(None,4)
            if len(fields)>=4 and fields[2]==process:
                selected.append(line)
        return "\n".join(selected)

    expected_notice = "你的回合 第 1 回合 经济 260 工业 115 粮食补给 400 消耗 0"
    watching_turn = False
    def wait(*labels, prefix=False, seconds=90, scroll=False, player=False, opening=False,
             fast_forward_from=None):
        deadline = time.monotonic() + seconds
        visible = []
        notice_tapped = False
        acknowledged = False
        turn_taps = 0
        while time.monotonic() < deadline:
            raw = adb("exec-out", "uiautomator", "dump", "/dev/tty")
            start, end = raw.find(b"<?xml"), raw.find(b"</hierarchy>")
            if start >= 0 and end >= start:
                xml = raw[start:end + len(b"</hierarchy>")]
                (evidence / "last-window.xml").write_bytes(xml)
                window = list(ET.fromstring(xml).iter("node"))
                # A fresh English AVD shows Android's immersive-mode introduction once.
                system = {node.get("text"): node for node in window if node.get("package") == "com.android.systemui"}
                if "Viewing full screen" in system and "Got it" in system:
                    tap(("Got it", system["Got it"]))
                    continue
                nodes = [node for node in window if node.get("package") == PACKAGE]
                visible = [(node.get("content-desc") or node.get("text") or "", node) for node in nodes]
                controls = dict(visible)
                if "继续回合" in controls:
                    notice = expected_notice
                    objective = next((s for s in controls if re.fullmatch(r"争夺目标 · 我方阵营 [1-9]\d*   敌方阵营 [1-9]\d*",s)),None)
                    if (notice is not None and notice not in controls) or not objective:
                        raise RuntimeError(f"Unexpected round notice: {list(controls)}")
                    if controls["继续回合"].get("enabled") == "true":
                        if notice_tapped:
                            # This modal has one focusable control. Use keyboard navigation if
                            # an immersive window transition swallowed the first touch.
                            adb("shell", "input", "keyevent", "KEYCODE_TAB", "KEYCODE_ENTER")
                        else:
                            tap(("继续回合", controls["继续回合"]))
                        notice_tapped = True
                        acknowledged = True
                    continue
                if watching_turn and "确认国家灭亡" in controls:
                    tap(("确认国家灭亡",controls["确认国家灭亡"]))
                    continue
                if watching_turn:
                    dialogue = next((s for s in controls if s.endswith("点击继续") and
                                     (s.startswith("剧情") or s.startswith("将领发言"))),None)
                    if dialogue:
                        tap((dialogue,controls[dialogue]))
                        continue
                notice_tapped = False
                for label in labels:
                    # The map is drawn while the round notice or a native command still owns input.
                    # End Turn is enabled by the HUD only when control has returned to the player.
                    if opening or label.startswith("地块 "):
                        end_turn = controls.get("结束回合")
                        if end_turn is None or end_turn.get("enabled") != "true" or (opening and not acknowledged):
                            continue
                    for actual, node in visible:
                        if player and " 玩家回合" not in actual:
                            continue
                        if actual == label or (prefix and actual.startswith(label)):
                            return actual, node
                if fast_forward_from is not None and any(
                    s.startswith(fast_forward_from) and " 玩家回合" in s for s in controls
                ):
                    # A restored board can appear before a round notice owns the window.
                    # Retry a lost touch only while the original player still owns this turn.
                    action = "结束回合并快进电脑行动"
                    if all(name in controls and controls[name].get("enabled") == "true"
                           for name in ("结束回合", action)):
                        if turn_taps >= 2:
                            raise RuntimeError(f"Two enabled fast-forward taps left {fast_forward_from} unchanged")
                        turn_taps += 1
                        print(f"Fast-forward tap {turn_taps} from {fast_forward_from}", flush=True)
                        tap((action, controls[action]))
                        continue
                if scroll:
                    pane=next((n for n in nodes if n.get("scrollable")=="true"),None)
                    if pane is None:
                        raise RuntimeError("Missing scrollable country list")
                    left,top,right,bottom=map(int,re.findall(r"-?\d+",pane.get("bounds")))
                    x=(left+right)//2
                    adb("shell","input","swipe",str(x),str((top+3*bottom)//4),
                        str(x),str((3*top+bottom)//4),"470")
            time.sleep(.4)
        raise RuntimeError(f"Expected {labels}; visible labels: {[s for s, _ in visible if s][:24]}")

    def tap(result):
        label, node = result
        left, top, right, bottom = map(int, re.findall(r"-?\d+", node.attrib["bounds"]))
        if right <= left or bottom <= top:
            raise RuntimeError(f"Cannot tap {label!r} with empty bounds {node.attrib['bounds']}")
        adb("shell", "input", "tap", str((left + right) // 2), str((top + bottom) // 2))

    def world_slots():
        directory = "files/independent-saves"
        names = adb("shell","run-as",PACKAGE,"ls",directory).decode().splitlines()
        return {s.strip() for s in names if re.fullmatch(r"world1805-v3\.btl-\d+", s.strip())}

    def snapshot_save(slot, name):
        directory = "files/independent-saves/" + slot
        files = adb("shell","run-as",PACKAGE,"ls",directory).decode().split()
        copies = []
        for bank in ("slot-a.ew4save","slot-b.ew4save"):
            if bank in files:
                data = adb("exec-out","run-as",PACKAGE,"cat",directory+"/"+bank)
                copies.append((struct.unpack_from("<Q",data,12)[0],data))
        if not copies:
            raise RuntimeError("The world save has no committed bank")
        (evidence/(name+".ew4save")).write_bytes(max(copies,key=lambda entry:entry[0])[1])

    def begin_frames():
        adb("shell","dumpsys","gfxinfo",PACKAGE,"reset")

    def end_frames(name):
        (evidence/(name+"-frames.txt")).write_bytes(adb("shell","dumpsys","gfxinfo",PACKAGE,"framestats"))
        (evidence/(name+"-memory.txt")).write_bytes(adb("shell","dumpsys","meminfo",PACKAGE))

    def enter_world():
        adb("shell", "am", "start", "-W", "-n", PACKAGE + "/.MainActivity")
        first = wait("1805 全球征服", "进入主菜单")
        if first[0] == "进入主菜单":
            tap(first)
            first = wait("1805 全球征服")
        tap(first)
        # These legacy journeys use the classic map's seats, tiles and save slots.
        choice = wait("返回旧地图", "战区目标")
        if choice[0] == "返回旧地图":
            tap(choice)
            wait("战区目标")

    def deploy_world(country):
        tap(wait("战区目标"))
        header=wait(f"第 1 回合 {country} ",prefix=True,player=True,opening=True)[0]
        print("Opening notice acknowledged, player controls ready:",header,flush=True)

    def record_muster(country, quote):
        # Crop bounds come from the real recruit control. The inset excludes the
        # card border, grade, treasury and price, which can differ by country.
        left, top, right, bottom = map(int,re.findall(r"-?\d+",quote[1].get("bounds")))
        sx,sy = (right-left)/72,(bottom-top)/65
        area = [round(left+7*sx),round(top+4*sy),round(left+57*sx),round(top+51*sy)]
        (evidence/(country+"-muster.png")).write_bytes(adb("exec-out","screencap","-p"))
        (evidence/(country+"-muster.json")).write_text(json.dumps({"offer":quote[0],"portrait":area},
            ensure_ascii=False),encoding="utf8")
        raw=adb("exec-out","screencap")
        width,height,fmt=struct.unpack_from("<3I",raw)
        start=len(raw)-width*height*4
        if fmt not in (1,2) or start not in (12,16):
            raise RuntimeError(f"Unsupported Android screenshot {width}x{height} format {fmt}, header {start}")
        sample=bytearray()
        for row in range(48):
            y=int(area[1]+(row+.5)*(area[3]-area[1])/48)
            for col in range(48):
                x=int(area[0]+(col+.5)*(area[2]-area[0])/48)
                pixel=start+4*(y*width+x)
                sample.extend(raw[pixel:pixel+3])
        (evidence/(country+"-muster.rgb")).write_bytes(sample)

    def verify_field(name):
        header = wait(HUD, prefix=True)[0]
        if not header.endswith(" 重点 加的斯 · 敌军控制"):
            raise RuntimeError(f"British priorities changed: {header}")
        wait("战场地图", prefix=True)
        (evidence / (name + ".png")).write_bytes(adb("exec-out", "screencap", "-p"))
        print(f"{name}: {header}", flush=True)

    SceneDevice(serial).prepare(apk)
    activity = adb("shell", "cmd", "package", "resolve-activity", "--brief", PACKAGE).decode()
    if PACKAGE + "/.MainActivity" not in activity:
        raise RuntimeError("Installed APK has no launchable MainActivity: " + activity)
    adb("shell","am","force-stop",PACKAGE)
    enter_world()
    if final_turn:
        expected_notice = None
        watching_turn = True
        slot = "world1805-v3.btl-"+str(time.time_ns()//1000)
        folder = "files/independent-saves/"+slot
        staging = "/data/local/tmp/ew4-final-"+slot+".ew4save"
        initial = evidence/"last-round.ew4save"
        adb("shell","run-as",PACKAGE,"mkdir","-p","files/independent-saves")
        adb("shell","run-as",PACKAGE,"mkdir",folder)
        adb("push",str(initial),staging)
        adb("shell","chmod","644",staging)
        adb("shell","run-as",PACKAGE,"cp",staging,folder+"/slot-a.ew4save")
        installed = adb("shell","run-as",PACKAGE,"sha256sum",folder+"/slot-a.ew4save").decode().split()[0]
        if installed!=hashlib.sha256(initial.read_bytes()).hexdigest():
            raise RuntimeError("The device fixture differs from the headless starting position")
        adb("shell","rm","-f",staging)
        tap(wait("读取世界征服"))
        tap(wait("继续 · ",prefix=True))
        wait("征服战败",seconds=360,fast_forward_from="第 180 回合 法国 ")
        snapshot_save(slot,"displayed-result")
        (evidence/"conquest-result.png").write_bytes(adb("exec-out","screencap","-p"))
        adb("shell","am","force-stop",PACKAGE)
        enter_world()
        tap(wait("读取世界征服"))
        tap(wait("继续 · ",prefix=True))
        wait("征服战败")
        snapshot_save(slot,"restored-result")
        return
    previous_slots = world_slots()
    if haiti or cavalry:
        country, seat, capital = ("大不列颠", "英国", "伦敦") if cavalry else ("海地", "海地", "太子港")
        treasury, industry, grain = (260,115,400) if cavalry else (85,35,230)
        site = "5055 豪恩斯洛骑兵营" if cavalry else "20992 莱凯"
        branch = "骑兵" if cavalry else "步兵"
        witness = "british-horse" if cavalry else "haiti"
        tap(wait(seat,scroll=True))
        tap(wait("部署重点"))
        tap(wait("守住 "+capital))
        expected_notice=f"你的回合 第 1 回合 经济 {treasury} 工业 {industry} 粮食补给 {grain} 消耗 0"
        deploy_world(country)
        created=world_slots()-previous_slots
        if len(created)!=1:
            raise RuntimeError("Expected one new campaign for "+country)
        slot=created.pop()
        tap(wait("地块 "+site+" 建筑",prefix=True))
        tap(wait("招募"+branch))
        quote=wait(("轻骑兵" if cavalry else "民兵")+" 编队 1 金币 ",prefix=True)
        record_muster(witness,quote)
        if cavalry:
            heavy=wait("重骑兵 编队 1 金币 ",prefix=True)
            record_muster("british-heavy-horse",heavy)
        price=re.search(r"金币 (\d+) 工业 (\d+)",quote[0])
        if not price:
            raise RuntimeError("Missing recruitment quotation: "+quote[0])
        if quote[1].get("selected") != "true":
            tap(quote)
        snapshot_save(slot,"recruit-before")
        tap(wait("确认购买"))
        header=f"第 1 回合 {country} 金币 {treasury-int(price[1])} 工业 {industry-int(price[2])} "
        wait(header,prefix=True)
        unit=wait("地块 "+site+" "+branch+" 兵力 ",prefix=True)[0]
        snapshot_save(slot,"recruit-after")
        tap(wait("暂停"))
        tap(wait("保存"))
        wait("已保存","从世界征服入口可以继续这盘棋。")
        snapshot_save(slot,"recruit-saved")
        adb("shell","am","force-stop",PACKAGE)
        enter_world()
        tap(wait("读取世界征服"))
        tap(wait("继续 · ",prefix=True))
        wait(header,prefix=True)
        wait(unit)
        snapshot_save(slot,"recruit-loaded")
        (evidence/("british-cavalry.png" if cavalry else "haiti-militia.png")).write_bytes(adb("exec-out","screencap","-p"))
        print("Paid recruitment after cold resume:",unit,flush=True)
        return
    if development:
        tap(wait("大清",scroll=True))
        tap(wait("部署重点"))
        tap(wait("守住 广州"))
        expected_notice="你的回合 第 1 回合 经济 195 工业 75 粮食补给 490 消耗 0"
        deploy_world("大清")
        tap(wait("地块 19408 梧州 建筑",prefix=True))
        tap(wait("招募步兵"))
        record_muster("qing",wait("民兵 编队 1 金币 ",prefix=True))
        tap(wait("关闭招募部队"))
        tap(wait("地块 19410 ",prefix=True))
        created=world_slots()-previous_slots
        if len(created)!=1:
            raise RuntimeError("Expected one new Qing campaign")
        qing_slot=created.pop()
        snapshot_save(qing_slot,"reform-before")
        tap(wait("城市军需与部队配发"))
        tap(wait("国家发展"))
        tap(wait("海军与远洋运输改革  0级",prefix=True))
        treasury=wait("第 1 回合 ",prefix=True)[0]
        if "大清 金币 120 工业 50 粮食 490" not in treasury:
            raise RuntimeError("Qing naval investment was not paid from the common treasury: "+treasury)
        snapshot_save(qing_slot,"reform-after")
        tap(wait("暂停"))
        tap(wait("保存"))
        wait("已保存","从世界征服入口可以继续这盘棋。")
        snapshot_save(qing_slot,"reform-saved")
        adb("shell","am","force-stop",PACKAGE)
        enter_world()
        tap(wait("读取世界征服"))
        tap(wait("继续 · ",prefix=True))
        wait("第 1 回合 大清 金币 120 工业 50 粮食 490 玩家回合",prefix=True)
        snapshot_save(qing_slot,"reform-loaded")
        tap(wait("地块 19410 ",prefix=True))
        tap(wait("城市军需与部队配发"))
        tap(wait("国家发展"))
        wait("海军与远洋运输改革  1级",prefix=True)
        (evidence/"qing-development.png").write_bytes(adb("exec-out","screencap","-p"))
        tap(wait("行政与战时动员改革  0级",prefix=True))
        wait("第 1 回合 大清 金币 45 工业 25 粮食 490 玩家回合",prefix=True)
        tap(wait("地块 19410 ",prefix=True))
        tap(wait("城市军需与部队配发"))
        tap(wait("国家发展"))
        wait("行政与战时动员改革  1级",prefix=True)
        print("Qing naval development paid, saved and available after cold resume", flush=True)
        adb("shell","am","force-stop",PACKAGE)
        enter_world()
        tap(wait("读取世界征服"))
        tap(wait("继续 · ",prefix=True))
        wait("第 1 回合 大清 金币 45 工业 25 粮食 490 玩家回合",prefix=True)
        process=adb("shell","pidof",PACKAGE).decode().strip()
        for kind,source,destination,hint in (("move",19410,19628,"可移动"),("attack",19628,19844,"可攻击")):
            choice=wait(f"地块 {destination} ",prefix=True)
            if hint not in choice[0]:
                tap(wait(f"地块 {source} ",prefix=True))
                choice=wait(f"地块 {destination} ",prefix=True)
            if hint not in choice[0]:
                raise RuntimeError(f"The Qing formation cannot {kind} here: {choice[0]}")
            snapshot_save(qing_slot,kind+"-before")
            remote=f"/data/local/tmp/ew4-qing-{kind}-{time.time_ns()}.mp4"
            recording=subprocess.Popen(["adb","-s",serial,"shell","screenrecord","--size","960x540","--time-limit","10",remote])
            try:
                time.sleep(1)
                tap(choice)
                signature=f'"kind":"{kind}","source":{source},"target":{destination}'
                sequence=None
                for _ in range(180):
                    log=game_events(process)
                    if sequence is None:
                        line=next((s for s in log.splitlines() if signature in s),None)
                        if line:
                            sequence=json.loads(line[line.index("{"):])["sequence"]
                    if sequence is not None and f"finished sequence={sequence}" in log:
                        break
                    time.sleep(.3)
                else:
                    raise RuntimeError(f"Qing {kind} did not complete on the battlefield")
                snapshot_save(qing_slot,kind+"-after")
                recording.wait(timeout=25)
                if recording.returncode:
                    raise RuntimeError(f"Android could not record the Qing {kind}")
                adb("pull",remote,str(evidence/("qing-"+kind+".mp4")))
            finally:
                if recording.poll() is None:
                    recording.terminate()
                    recording.wait(timeout=10)
        print("The Guangzhou infantry marched to the delta and exchanged fire with the British fleet",flush=True)
        return
    if not (france_only or supply_journey or field_report):
        tap(wait("英国"))
        tap(wait("部署重点"))
        tap(wait("争夺 加的斯"))
        deploy_world("大不列颠")
        verify_field("opening")
        created = world_slots() - previous_slots
        if len(created) != 1:
            raise RuntimeError(f"Expected one new British campaign, observed {created}")
        slot = created.pop()
        # This move distinguishes a restored save from a fresh British opening with the same treasury.
        ship_destination = 13252 if turning else 13685
        moved_ship = f"地块 {ship_destination} 海军 兵力 306/306 移动 0 士气 0 纳尔逊 国家 1"
        vacated_sea = "地块 13686 空地 国家 -1"
        tap(wait("地块 13686 海军 兵力 306/306 移动 3 士气 0 纳尔逊 国家 1"))
        destination = f"地块 {ship_destination} 空地 国家 -1 可移动"
        offer = wait(destination)
        if field_report or expect_motion:
            snapshot_save(slot,"sail-before")
            begin_frames()
        tap(offer)
        # The immersive window can change between the accessibility snapshot and
        # the injected touch. Repeat only while the *same* move is still offered.
        # A different selection or a ship on another cell must fail qualification.
        for _ in range(2):
            time.sleep(2)
            label, node = wait(moved_ship, destination, prefix=True)
            if label.startswith(moved_ship):
                break
            print("Destination still empty and reachable, re-reading the offered move", node.get("bounds"), flush=True)
            tap((label,node))
        wait(moved_ship, prefix=True)
        wait(vacated_sea, prefix=True)
        if field_report or expect_motion:
            snapshot_save(slot,"sail-after")
            end_frames("fleet")
            process = adb("shell","pidof",PACKAGE).decode().strip()
            events = game_events(process)
            (evidence/"fleet-log.txt").write_text(events,encoding="utf8")
            if expect_motion:
                rows=[json.loads(line[line.index("{"):]) for line in events.splitlines() if '"kind":"move"' in line]
                move=next(row for row in rows if row["source"]==13686 and row["target"]==ship_destination)
                def center(tile):
                    row,col=divmod(tile,216)
                    return (64*col-(32 if row%2==0 else 0),54*(row-1))
                route=[center(tile) for tile in move["path"]]
                track=move["track"]
                if not move["actorId"] or tuple(track[0][:2])!=route[0] or tuple(track[-1][:2])!=route[-1]:
                    raise RuntimeError("Fleet animation endpoints differ from the committed move")
                for x,y,_ in track:
                    if not any(abs(x-cx)<=32.1 and abs(y-cy)<=36.1-abs(x-cx)*18/32 for cx,cy in route):
                        raise RuntimeError("Fleet crossed outside the committed hex path")
                if turning and not any(abs(p[2])>.1 for p in track):
                    raise RuntimeError("The open-water maneuver did not turn")
        print("before save:", moved_ship, flush=True)
        tap(wait("暂停"))
        tap(wait("保存"))
        wait("已保存", "从世界征服入口可以继续这盘棋。")
        snapshot_save(slot,"saved")
        adb("shell", "am", "force-stop", PACKAGE)
        if upgrade_to:
            baseline=hashlib.sha256(apk.read_bytes()).hexdigest()
            candidate=SceneDevice(serial).prepare(upgrade_to)
            if candidate==baseline: raise RuntimeError("Upgrade requires two distinct signed packages")
            snapshot_save(slot,"after-install")
            if (evidence/"saved.ew4save").read_bytes()!=(evidence/"after-install.ew4save").read_bytes():
                raise RuntimeError("Installing the signed update altered the existing save bank")
            (evidence/"upgrade.json").write_text(json.dumps({"before":baseline,"after":candidate}),encoding="ascii")
        enter_world()
        tap(wait("读取世界征服"))
        tap(wait("继续 · ", prefix=True))
        verify_field("resumed")
        wait(moved_ship, prefix=True)
        wait(vacated_sea, prefix=True)
        snapshot_save(slot,"loaded")
        print("after cold resume:", moved_ship, flush=True)
        return

    tap(wait("法国"))
    tap(wait("部署重点"))
    tap(wait("守住 巴黎"))
    expected_notice = "你的回合 第 1 回合 经济 210 工业 110 粮食补给 430 消耗 0"
    deploy_world("法国")
    tap(wait("地块 6572 ",prefix=True))
    created = world_slots()-previous_slots
    if len(created) != 1:
        raise RuntimeError("Expected one new French campaign")
    french_slot = created.pop()
    tap(wait("城市军需与部队配发"))
    tap(wait("制造 骑炮牵引",prefix=True))
    header = wait("第 1 回合 ",prefix=True)[0]
    if "金币 188 工业 96 粮食 430" not in header:
        raise RuntimeError("Unexpected treasury after manufacture: "+header)
    tap(wait("城市军需与部队配发"))
    wait("骑炮牵引　第 2 回合完工",prefix=True)
    # Closing the supply report returns control to the same selected hex.
    adb("shell","input","keyevent","KEYCODE_BACK")
    if field_report:
        tap(wait("战区沙盘"))
        tap(wait("乌尔姆 · ",prefix=True))
        tap(wait("地块 6797 ",prefix=True))
        target = wait("地块 6799 ",prefix=True)
        if "可攻击" not in target[0]:
            raise RuntimeError("Ulm is not a legal target for the French battery: "+target[0])
        snapshot_save(french_slot,"shot-before")
        if record_video:
            remote = "/data/local/tmp/ew4-field-"+str(time.time_ns())+".mp4"
            video=subprocess.Popen(["adb","-s",serial,"shell","screenrecord","--size","960x540",
                                    "--time-limit","8",remote])
        process = adb("shell","pidof",PACKAGE).decode().strip()
        begin_frames()
        tap(target)
        # Read the real battle result before continuing any turn notices.
        for _ in range(45):
            log = game_events(process)
            if '"kind":"attack","source":6797,"target":6799' in log:
                break
            time.sleep(.3)
        else:
            raise RuntimeError("No artillery command settled on the displayed target")
        snapshot_save(french_slot,"shot-after")
        event=next(json.loads(line[line.index("{"):]) for line in reversed(log.splitlines())
                   if '"kind":"attack","source":6797,"target":6799' in line)
        sequence=event["sequence"]
        for _ in range(110):
            rendered=game_events(process)
            if f"finished sequence={sequence}" in rendered:
                break
            time.sleep(.3)
        else:
            raise RuntimeError("The displayed artillery command never returned control")
        if expect_motion and (f"projectile sequence={sequence} " not in rendered or
                              f"impact sequence={sequence} " not in rendered):
            raise RuntimeError("No visible flight and impact for the committed command")
        end_frames("artillery")
        (evidence/"artillery-log.txt").write_text(rendered, encoding="utf8")
        if record_video:
            if video.wait(timeout=15)!=0:
                raise RuntimeError("Device recording failed")
            adb("pull",remote,str(evidence/"artillery.mp4"))
            adb("shell","rm","-f",remote)
        if not supply_journey:
            return
        tap(wait("战区沙盘"))
        tap(wait("巴黎 · ",prefix=True))
    expected_notice = None
    watching_turn = True
    tap(wait("结束回合并快进电脑行动"))
    wait("第 2 回合 法国 ",prefix=True,seconds=300,player=True)
    tap(wait("地块 6572 ",prefix=True))
    tap(wait("城市军需与部队配发"))
    wait("骑炮牵引 库存 1",prefix=True)
    adb("shell","input","keyevent","KEYCODE_BACK")
    tap(wait("战区沙盘"))
    tap(wait("乌尔姆 · ",prefix=True))
    tap(wait("地块 6797 ",prefix=True))
    tap(wait("城市军需与部队配发"))
    tap(wait("配发 骑炮牵引",prefix=True))
    tap(wait("暂停"))
    tap(wait("保存"))
    wait("已保存","从世界征服入口可以继续这盘棋。")
    snapshot_save(french_slot,"shipment-before")
    adb("shell","am","force-stop",PACKAGE)
    enter_world()
    tap(wait("读取世界征服"))
    tap(wait("继续 · ",prefix=True))
    wait("第 2 回合 ",prefix=True)
    snapshot_save(french_slot,"shipment-resumed")
    print("French order manufactured, dispatched to the battery and cold resumed",flush=True)
    if arrival:
        # The shipment follows this battery by identity while the other countries take real turns.
        action = "结束回合" if animated else "结束回合并快进电脑行动"
        turns = []
        for round_number in range(2, 12):
            tap(wait("战区沙盘"))
            tap(wait("乌尔姆 · ",prefix=True))
            tap(wait("地块 6797 ",prefix=True))
            tap(wait("城市军需与部队配发"))
            cargo = wait("骑炮牵引 运输中","装备 骑炮牵引",prefix=True)[0]
            (evidence/f"shipment-round-{round_number}.txt").write_text(cargo,encoding="utf8")
            adb("shell","input","keyevent","KEYCODE_BACK")
            if cargo.startswith("装备"):
                if not turns:
                    raise RuntimeError("The shipment arrived before another turn elapsed")
                tap(wait("暂停"))
                tap(wait("保存"))
                wait("已保存","从世界征服入口可以继续这盘棋。")
                snapshot_save(french_slot,"shipment-delivered")
                adb("shell","am","force-stop",PACKAGE)
                enter_world()
                tap(wait("读取世界征服"))
                tap(wait("继续 · ",prefix=True))
                wait(f"第 {round_number} 回合 法国 ",prefix=True,player=True)
                snapshot_save(french_slot,"shipment-delivered-loaded")
                tap(wait("战区沙盘"))
                tap(wait("乌尔姆 · ",prefix=True))
                tap(wait("地块 6797 ",prefix=True))
                tap(wait("城市军需与部队配发"))
                wait("装备 骑炮牵引",prefix=True)
                (evidence/"field-battery-equipped.png").write_bytes(adb("exec-out","screencap","-p"))
                print(f"Battery equipped on round {round_number}: {cargo}",flush=True)
                break
            control = wait(action)
            begin_frames()
            start = time.monotonic()
            tap(control)
            header = wait(f"第 {round_number+1} 回合 法国 ",prefix=True,seconds=1800 if animated else 300,player=True)[0]
            turns.append({"round":round_number,"mode":action,"wall_seconds":time.monotonic()-start,"returned_to":header})
            end_frames(f"world-round-{round_number}")
            (evidence/"player-turns.json").write_text(json.dumps(turns,ensure_ascii=False,indent=2),encoding="utf8")
        else:
            raise RuntimeError("The dispatched carriage did not reach the French battery")


if __name__ == "__main__":
    if sys.argv[1] == "--compare-muster":
        # Both screenshots come from independent first-turn campaigns on the
        # same device. Compare just the troops, excluding flags, text and cost.
        a,b=(Path(file).read_bytes() for file in sys.argv[2:4])
        if len(a)!=48*48*3 or len(b)!=len(a):
            raise ValueError("Incomplete first-grade formation portraits")
        for name,start,end in (("upper silhouette",0,24),("lower silhouette",24,48)):
            pairs=[max(abs(a[i+c]-b[i+c]) for c in range(3)) for i in range(start*48*3,end*48*3,3)]
            changed=sum(delta>24 for delta in pairs)
            if changed < len(pairs)*.035:
                raise ValueError(f"Indistinguishable {name} in {sys.argv[2:4]}: {changed}/{len(pairs)} pixels")
            print(f"Visible difference in {name}: {changed}/{len(pairs)}")
        sys.exit(0)
    evidence=Path(sys.argv[3])
    verify(sys.argv[1],Path(sys.argv[2]),evidence,"--supply" in sys.argv[4:],
           "--field-report" in sys.argv[4:],"--record" in sys.argv[4:],
           "--turning" in sys.argv[4:],"--expect-motion" in sys.argv[4:], "--development" in sys.argv[4:],
           "--arrival" in sys.argv[4:], "--animated" in sys.argv[4:], "--haiti" in sys.argv[4:], "--france" in sys.argv[4:],
           "--final-turn" in sys.argv[4:], "--cavalry" in sys.argv[4:],
           Path(sys.argv[sys.argv.index("--upgrade-to")+1]) if "--upgrade-to" in sys.argv[4:] else None)
