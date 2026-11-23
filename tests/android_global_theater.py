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
    # Select a visible French formation and execute one of the offered legal moves.
    # The camera and legal destinations can vary with the generated opening.
    _, controls = find(lambda s: bool(re.match(r"地块 \d+ .*兵力 .* 国家 0\b", s)))
    sources = [label for label in controls if re.match(r"地块 \d+ .*兵力 .* 国家 0\b", label)]
    device.save(slot, out / "before-move.ew4save")
    action = None
    for label in sources:
        source = int(label.split()[1])
        find(lambda s: s.startswith(f"地块 {source} "), tap=True)
        choices = [(s, n) for s, n in device.window() if s.startswith("地块 ") and " 可移动" in s]
        if not choices:
            continue
        offer, node = choices[0]
        destination = int(offer.split()[1])
        device.tap(offer, [(offer, node)])
        moved, _ = find(lambda s: s.startswith(f"地块 {destination} ") and "兵力 " in s and "移动 0 " in s)
        device.save(slot, out / "after-move.ew4save")
        proof = subprocess.run([args.host, "compare-world-command", assets, out / "before-move.ew4save",
                                out / "after-move.ew4save", "move", str(source), str(destination)],
                               check=True, capture_output=True, text=True)
        action = {"source": source, "destination": destination, "offered": offer, "settled": moved,
                  "comparison": proof.stdout.strip()}
        break
    if action is None:
        raise AssertionError("No visible French formation offered a legal move")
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
    find(lambda s: s == "战区沙盘", tap=True)
    find(lambda s: s == "战报与荣誉", tap=True)
    report, _ = find(lambda s: "【作战目标与模式】" in s and "【友方战区协同与国家支援】" in s)
    if "本次任用 " not in report:
        raise AssertionError(f"No appointed officer named on the resumed theater report: {report}")
    device.screenshot(out / "command-report.png")
    (out / "result.json").write_text(json.dumps({
        "serial": args.serial, "avd": "EW4_delivery", "apk_sha256": digest, "slot": slot,
        "map_sha256": hashlib.sha256((assets / "theater/world1805.bin").read_bytes()).hexdigest(),
        "menu": menu, "classic_menu": classic_menu, "opening": opening, "settled": settled, "resumed": resumed, "player_move": action,
        "command_report": report,
        "save_generations": generations, "comparison": compare.stdout.strip(),
    }, ensure_ascii=False, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
