"""Audit W1 Batch 3 regional depth (Balkans-Levant-Persia, Channel-Britain-North America-Caribbean, East Asia) and 32-nation sanity."""
import argparse
from collections import deque
import csv
import json
from pathlib import Path
import struct
import subprocess


def hex_dist(a: int, b: int, width: int) -> int:
    ax, ay = a % width, a // width
    bx, by = b % width, b // width
    ax_c = ax - (ay - (ay & 1)) // 2
    bx_c = bx - (by - (by & 1)) // 2
    dx = bx_c - ax_c
    dz = by - ay
    return max(abs(dx), abs(-dx - dz), abs(dz))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("game", "assets", "output"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)

    btl = (args.assets / "world1805-theater.btl").read_bytes()
    width, height, country_count, _, _ = struct.unpack_from("<5i", btl, 16)
    if (width, height, country_count) != (216, 150, 32):
        raise AssertionError(f"Unexpected theater dimensions/countries: {(width, height, country_count)}")

    world_bin = (args.assets / "theater/world1805.bin").read_bytes()
    raw_settlements = json.loads((args.assets / "theater/settlements.json").read_text(encoding="utf8"))
    settlements = {s["name"]: s for s in raw_settlements if s.get("tile") is not None}
    g_raw_settlements = json.loads((args.assets / "global/settlements.json").read_text(encoding="utf8"))
    g_settlements = {s["name"]: s for s in g_raw_settlements if s.get("tile") is not None}
    opening = json.loads((args.assets / "theater/opening.json").read_text(encoding="utf8"))
    centers = [int(x) for x in (args.assets / "theater/command-centers.txt").read_text(encoding="ascii").split()]
    if len(opening) != 32 or len(centers) != 19:
        raise AssertionError(f"Expected 32 openings and 19 theater centers, got {len(opening)} / {len(centers)}")

    # 32-nation opening ledger sanity check.
    total_tiles = width * height
    for idx, entry in enumerate(opening):
        if not entry.get("commandName"):
            raise AssertionError(f"Opening {idx} ({entry.get('country')}) lacks commandName")
        objs = entry.get("objectives", [])
        if len(objs) < 2:
            raise AssertionError(f"Opening {idx} ({entry.get('country')}) has insufficient objectives: {len(objs)}")
        for obj in objs:
            t = int(obj["tile"])
            if not (0 <= t < total_tiles):
                raise AssertionError(f"Opening {idx} objective tile out of range: {t}")

    def tile_of(name: str) -> int:
        tile = settlements.get(name, {}).get("tile")
        if tile is None:
            raise AssertionError(f"Missing Batch 3 settlement tile on theater board: {name}")
        return int(tile)

    def g_tile_of(name: str) -> int | None:
        t = g_settlements.get(name, {}).get("tile")
        return int(t) if t is not None else None

    for city in ("贝尔格莱德", "尼什", "耶路撒冷", "克尔曼沙赫", "多佛", "里士满", "保定", "襄阳", "常德", "大田", "骏府"):
        if g_tile_of(city) is not None:
            raise AssertionError(f"Batch 3 depth city {city} was already in 1805 global map")
        _ = tile_of(city)

    corridor_checks = [
        # Balkans - Anatolia - Levant - Egypt - Persia (15 corridors)
        ("萨拉热窝", "索非亚", 4, 9),
        ("索非亚", "埃迪尔内", 2, 6),
        ("埃迪尔内", "君士坦丁堡", 2, 6),
        ("君士坦丁堡", "萨洛尼卡", 4, 8),
        ("君士坦丁堡", "安卡拉", 2, 6),
        ("安卡拉", "科尼亚", 3, 7),
        ("科尼亚", "士麦那", 3, 7),
        ("科尼亚", "阿达纳", 2, 5),
        ("阿达纳", "阿勒颇", 2, 5),
        ("阿勒颇", "大马士革", 3, 7),
        ("大马士革", "开罗", 6, 11),
        ("开罗", "亚历山大港", 2, 5),
        ("巴格达", "大马士革", 2, 6),
        ("巴格达", "德黑兰", 3, 7),
        ("德黑兰", "大不里士", 3, 7),
        # Channel - Britain - North America - Caribbean (12 corridors)
        ("伦敦", "伯明翰", 2, 6),
        ("伯明翰", "曼彻斯特", 1, 4),
        ("曼彻斯特", "爱丁堡", 2, 6),
        ("伦敦", "朴次茅斯", 2, 5),
        ("朴次茅斯", "普利茅斯", 3, 7),
        ("华盛顿", "巴尔的摩", 1, 3),
        ("巴尔的摩", "费城", 2, 5),
        ("费城", "纽约", 2, 6),
        ("纽约", "波士顿", 5, 11),
        ("华盛顿", "查尔斯顿", 11, 18),
        ("查尔斯顿", "新奥尔良", 9, 15),
        ("太子港", "海地角", 1, 3),
        # East Asia - Qing Coast - Korea - Japan - SE Asia (23 corridors)
        ("盛京", "北京", 6, 12),
        ("北京", "天津", 1, 3),
        ("天津", "济南", 5, 10),
        ("济南", "江宁", 7, 13),
        ("江宁", "苏州", 2, 5),
        ("苏州", "杭州", 1, 3),
        ("杭州", "福州", 6, 11),
        ("福州", "广州", 6, 11),
        ("广州", "武昌汉口", 9, 16),
        ("武昌汉口", "长沙", 3, 7),
        ("西安", "开封", 3, 7),
        ("平壤", "汉城", 2, 6),
        ("汉城", "大邱", 2, 6),
        ("大邱", "釜山", 1, 4),
        ("釜山", "长崎", 3, 8),
        ("长崎", "广岛", 2, 6),
        ("广岛", "大坂", 1, 4),
        ("名古屋", "江户", 1, 4),
        ("升龙", "顺化", 5, 10),
        ("顺化", "嘉定", 5, 10),
        ("阿玛拉补罗", "仰光", 6, 11),
        ("仰光", "曼谷", 4, 9),
        ("曼谷", "清迈", 6, 11),
    ]
    summary_lines = ["corridor\ta\tb\thex_dist_1805\thex_dist_3205\tinf_turns(2h/t)\tcav_turns(4h/t)"]
    shifted_coords = 0
    for a, b, lo, hi in corridor_checks:
        ta, tb = tile_of(a), tile_of(b)
        d = hex_dist(ta, tb, width)
        if not (lo <= d <= hi):
            raise AssertionError(f"Batch 3 corridor {a}->{b} distance {d} outside [{lo}, {hi}]")
        ga, gb = g_tile_of(a), g_tile_of(b)
        gd = str(hex_dist(ga, gb, width)) if ga is not None and gb is not None else "new"
        if ga is not None and ga != ta:
            shifted_coords += 1
        summary_lines.append(f"{a}->{b}\t{ta}\t{tb}\t{gd}\t{d}\t{(d + 1) // 2}\t{(d + 3) // 4}")
    if shifted_coords < 10:
        raise AssertionError(f"Expected >= 10 shifted Batch 3 corridor endpoints vs 1805, got {shifted_coords}")

    portsmouth = tile_of("朴次茅斯")
    if world_bin[16 + portsmouth * 12] != 1:
        raise AssertionError(f"Expected Portsmouth coastal port terrain at tile {portsmouth}")

    def bfs_reachable(src: int, dst: int, sea: bool = False) -> bool:
        visited = {src}
        q = deque([src])
        while q:
            cur = q.popleft()
            if cur == dst:
                return True
            x, y = cur % width, cur // width
            shift = y % 2
            for dx, dy in ((1, 0), (shift, 1), (shift - 1, 1), (-1, 0), (shift - 1, -1), (shift, -1)):
                nx, ny = x + dx, y + dy
                if not (0 <= nx < width and 0 <= ny < height):
                    continue
                nb = ny * width + nx
                if nb in visited:
                    continue
                is_sea = world_bin[16 + nb * 12] == 1
                if sea and not is_sea and nb != dst:
                    continue
                if not sea and is_sea:
                    continue
                visited.add(nb)
                q.append(nb)
        return False

    for a, b in (
        ("萨拉热窝", "君士坦丁堡"),
        ("贝尔格莱德", "索非亚"),
        ("君士坦丁堡", "开罗"),
        ("大马士革", "德黑兰"),
        ("伦敦", "爱丁堡"),
        ("波士顿", "新奥尔良"),
        ("盛京", "广州"),
        ("西安", "襄阳"),
        ("平壤", "釜山"),
        ("江户", "长崎"),
        ("阿玛拉补罗", "清迈"),
    ):
        if not bfs_reachable(tile_of(a), tile_of(b), sea=False):
            raise AssertionError(f"Broken land connectivity in Batch 3 corridor: {a} -> {b}")

    for a, b in (
        ("太子港", "金斯敦"),
        ("金斯敦", "哈瓦那"),
        ("釜山", "长崎"),
        ("朴次茅斯", "加的斯"),
    ):
        if not bfs_reachable(tile_of(a), tile_of(b), sea=True):
            raise AssertionError(f"Broken sea lane connectivity in Batch 3 corridor: {a} -> {b}")

    # Verify live world-scene openings for Turkey (7), Britain (1), USA (8), Qing (11), Japan (20), Egypt (25).
    for label, seat, city_a, city_b in (
        ("tur-batch3", 7, "君士坦丁堡", "士麦那"),
        ("gbr-batch3", 1, "伦敦", "金斯敦"),
        ("usa-batch3", 8, "华盛顿", "纽约"),
        ("chi-batch3", 11, "北京", "广州"),
        ("jap-batch3", 20, "江户", "大坂"),
        ("egy-batch3", 25, "开罗", "亚历山大港"),
    ):
        ta, tb = tile_of(city_a), tile_of(city_b)
        script = args.output / f"{label}.txt"
        script.write_text(f"frame start {ta} {tb}\nnext\nframe r2 {ta} {tb}\n", encoding="ascii")
        dest = args.output / label
        res = subprocess.run(
            [str(args.game), "world-scene", str(args.assets), str(seat), "1815", str(script), str(dest), "world1805-theater.btl"],
            text=True, capture_output=True,
        )
        if res.returncode != 0:
            raise RuntimeError(f"Batch 3 opening failed for {label} (seat {seat}):\n{res.stderr}")
        with (dest / "observations.tsv").open(encoding="utf8", newline="") as stream:
            obs = {row["frame"]: row for row in csv.DictReader(stream, delimiter="\t")}
        if obs["r2"]["round"] != "2":
            raise AssertionError(f"{label} did not advance cleanly to round 2")

    (args.output / "batch3-depth-metrics.tsv").write_text("\n".join(summary_lines) + "\n", encoding="utf8")
    print(f"Batch 3 regional depth passed: Balkans-Levant, Channel-Caribbean & East Asia verified across {len(corridor_checks)} corridors, 32 nation ledgers, and 6 live openings.")


if __name__ == "__main__":
    main()
