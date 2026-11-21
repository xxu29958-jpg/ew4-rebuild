"""Move Nelson in the British 1805 opening, save, and cold-resume on a fresh AVD."""
import hashlib
import re
import struct
import subprocess
import sys
import time
import xml.etree.ElementTree as ET
from pathlib import Path

PACKAGE = "org.ew4.rebuild"
HUD = "第 1 回合 大不列颠 金币 260 工业 115 粮食 400 玩家回合 重点 加的斯 · 敌军控制"


def verify(serial, apk, evidence, supply_journey=False):
    def adb(*args):
        return subprocess.check_output(["adb", "-s", serial, *args], timeout=60)

    if adb("emu", "avd", "name").decode().splitlines()[0].strip() != "EW4_delivery":
        raise RuntimeError("This test requires its disposable EW4_delivery AVD")
    evidence.mkdir(parents=True, exist_ok=True)

    expected_notice = "你的回合 第 1 回合 经济 260 工业 115 粮食补给 400 消耗 0"
    watching_turn = False
    def wait(*labels, prefix=False, seconds=90):
        deadline = time.monotonic() + seconds
        visible = []
        notice_tapped = False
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
                    for actual, node in visible:
                        if actual == label or (prefix and actual.startswith(label)):
                            return actual, node
            time.sleep(.4)
        raise RuntimeError(f"Expected {labels}; visible labels: {[s for s, _ in visible if s][:24]}")

    def tap(result, *, back_if_clipped=False):
        label, node = result
        left, top, right, bottom = map(int, re.findall(r"-?\d+", node.attrib["bounds"]))
        if right <= left or bottom <= top:
            if back_if_clipped:
                # Android Back also opens the pause menu on an immersive battlefield.
                adb("shell", "input", "keyevent", "KEYCODE_BACK")
                return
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

    def enter_world():
        adb("shell", "am", "start", "-W", "-n", PACKAGE + "/.MainActivity")
        first = wait("1805 全球征服", "进入主菜单")
        if first[0] == "进入主菜单":
            tap(first)
            first = wait("1805 全球征服")
        tap(first)

    def verify_field(name):
        wait(HUD)
        wait("战场地图", prefix=True)
        (evidence / (name + ".png")).write_bytes(adb("exec-out", "screencap", "-p"))
        print(f"{name}: {HUD}", flush=True)

    print(adb("install", "-r", str(apk)).decode(), flush=True)
    installed = adb("shell", "pm", "path", PACKAGE).decode().strip().removeprefix("package:")
    installed_hash = adb("shell", "sha256sum", installed).decode().split()[0]
    with apk.open("rb") as stream:
        if installed_hash != hashlib.file_digest(stream, "sha256").hexdigest():
            raise RuntimeError("Installed package differs from the signed candidate")
    activity = adb("shell", "cmd", "package", "resolve-activity", "--brief", PACKAGE).decode()
    if PACKAGE + "/.MainActivity" not in activity:
        raise RuntimeError("Installed APK has no launchable MainActivity: " + activity)
    adb("shell","am","force-stop",PACKAGE)
    enter_world()
    previous_slots = world_slots()
    tap(wait("英国"))
    tap(wait("部署重点"))
    tap(wait("争夺 加的斯"))
    tap(wait("战区目标"))
    verify_field("opening")
    created = world_slots() - previous_slots
    if len(created) != 1:
        raise RuntimeError(f"Expected one new British campaign, observed {created}")
    slot = created.pop()
    # This move distinguishes a restored save from a fresh British opening with the same treasury.
    moved_ship = "地块 13685 海军 兵力 306/306 移动 0 士气 0 纳尔逊 国家 1"
    vacated_sea = "地块 13686 空地 国家 -1"
    tap(wait("地块 13686 海军 兵力 306/306 移动 3 士气 0 纳尔逊 国家 1"))
    destination = "地块 13685 空地 国家 -1 可移动"
    tap(wait(destination))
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
    print("before save:", moved_ship, flush=True)
    tap(wait("暂停"), back_if_clipped=True)
    tap(wait("保存"))
    wait("已保存", "从世界征服入口可以继续这盘棋。")
    snapshot_save(slot,"saved")
    adb("shell", "am", "force-stop", PACKAGE)
    enter_world()
    tap(wait("读取世界征服"))
    tap(wait("继续 · ", prefix=True))
    verify_field("resumed")
    wait(moved_ship, prefix=True)
    wait(vacated_sea, prefix=True)
    snapshot_save(slot,"loaded")
    print("after cold resume:", moved_ship, flush=True)
    if not supply_journey:
        return

    adb("shell","am","force-stop",PACKAGE)
    enter_world()
    previous_slots = world_slots()
    tap(wait("法国"))
    tap(wait("部署重点"))
    tap(wait("守住 巴黎"))
    expected_notice = "你的回合 第 1 回合 经济 210 工业 110 粮食补给 430 消耗 0"
    tap(wait("战区目标"))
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
    expected_notice = None
    watching_turn = True
    tap(wait("结束回合并快进电脑行动"))
    wait("第 2 回合 ",prefix=True,seconds=300)
    tap(wait("地块 6572 ",prefix=True))
    tap(wait("城市军需与部队配发"))
    wait("骑炮牵引 库存 1",prefix=True)
    adb("shell","input","keyevent","KEYCODE_BACK")
    tap(wait("战区沙盘"))
    tap(wait("乌尔姆 · ",prefix=True))
    tap(wait("地块 6797 ",prefix=True))
    tap(wait("城市军需与部队配发"))
    tap(wait("配发 骑炮牵引",prefix=True))
    tap(wait("暂停"),back_if_clipped=True)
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


if __name__ == "__main__":
    verify(sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3]), "--supply" in sys.argv[4:])
