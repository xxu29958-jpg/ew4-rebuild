"""Verify the signed 1805 global entry, independent save, and cold resume on EW4_delivery."""
import argparse
import hashlib
import json
import re
import struct
import subprocess
import time
from pathlib import Path

from android_scene_device import PACKAGE, SceneDevice


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("serial")
    for name in ("apk", "host", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    device = SceneDevice(args.serial)
    out = args.output
    out.mkdir(parents=True, exist_ok=False)
    digest = device.prepare(args.apk)
    assets = args.apk.parent / "assets"

    def slots():
        if "independent-saves" not in device.adb("shell", "run-as", PACKAGE, "ls", "files").decode().split():
            return set()
        return set(device.adb("shell", "run-as", PACKAGE, "ls", "files/independent-saves").decode().split())

    def launch():
        device.adb("shell", "am", "force-stop", PACKAGE)
        device.adb("shell", "am", "start", "-W", "-n", PACKAGE + "/.MainActivity")

    def find(matches, *, tap=False, dismiss=False, timeout=100):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            nodes = device.window()
            for label, node in nodes:
                if matches(label) and node.get("enabled") == "true":
                    if tap:
                        device.tap(label, [(label, node)])
                    return label, [text for text, _ in nodes if text]
            if dismiss:
                for label, node in nodes:
                    if label in ("进入主菜单", "继续回合", "确认国家灭亡") or label.endswith(" 点击继续"):
                        device.tap(label, [(label, node)])
                        break
            time.sleep(.3)
        raise RuntimeError(f"Expected control unavailable: {[text for text, _ in nodes if text]}")

    launch()
    find(lambda s: s == "1805 全球征服", tap=True, dismiss=True)
    _, menu = find(lambda s: s == "霸权目标")
    if "全球征服" not in menu or "返回旧地图" not in menu:
        raise AssertionError(f"Expected both modes on the new world map: {menu}")
    device.screenshot(out / "country-selection.png")
    find(lambda s: s == "返回旧地图", tap=True)
    _, classic_menu = find(lambda s: s == "战区目标")
    find(lambda s: s == "进入战区地图", tap=True)
    find(lambda s: s == "霸权目标")
    before = slots()
    find(lambda s: s == "全球征服", tap=True)
    opening, _ = find(lambda s: s.startswith("第 1 回合 法国") and "模式:全球征服" in s, dismiss=True)
    new_slots = slots() - before
    if len(new_slots) != 1 or not re.fullmatch(r"world1805-theater\.btl-\d+", next(iter(new_slots))):
        raise AssertionError(f"Expected exactly one new theater save: {new_slots}")
    slot, = new_slots
    device.screenshot(out / "global-opening.png")
    find(lambda s: s == "结束回合并快进电脑行动", tap=True)
    target = lambda s: s.startswith("第 2 回合 法国") and "模式:全球征服" in s and "玩家回合" in s
    settled, _ = find(target, dismiss=True, timeout=360)
    device.save(slot, out / "settled.ew4save")
    launch()
    find(lambda s: s == "继续游戏", tap=True, dismiss=True)
    resumed, _ = find(target, dismiss=True)
    device.screenshot(out / "cold-resume.png")
    device.save(slot, out / "resumed.ew4save")
    compare = subprocess.run([str(args.host), "compare-world-saves", str(assets),
                              str(out / "settled.ew4save"), str(out / "resumed.ew4save")],
                             capture_output=True, text=True)
    if compare.returncode:
        raise RuntimeError(compare.stderr.strip())
    generations = [struct.unpack_from("<Q", (out / name).read_bytes(), 12)[0]
                   for name in ("settled.ew4save", "resumed.ew4save")]
    (out / "result.json").write_text(json.dumps({
        "serial": args.serial, "avd": "EW4_delivery", "apk_sha256": digest, "slot": slot,
        "map_sha256": hashlib.sha256((assets / "theater/world1805.bin").read_bytes()).hexdigest(),
        "menu": menu, "classic_menu": classic_menu, "opening": opening, "settled": settled, "resumed": resumed,
        "save_generations": generations, "comparison": compare.stdout.strip(),
    }, ensure_ascii=False, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
