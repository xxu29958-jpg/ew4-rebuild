"""Audit W1 Batch 1 regional depth (Rhine-Low Countries & Northern Italy-Alps) and 32-nation theater openings."""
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
    g_btl = (args.assets / "world1805-v3.btl").read_bytes()
    width, height, country_count, building_count, army_count = struct.unpack_from("<5i", btl, 16)
    g_w, g_h, g_cc, g_bc, _ = struct.unpack_from("<5i", g_btl, 16)
    if (width, height, country_count) != (216, 150, 32):
        raise AssertionError(f"Unexpected theater dimensions/countries: {(width, height, country_count)}")

    world_bin = (args.assets / "theater/world1805.bin").read_bytes()
    settlements = {s["name"]: s for s in json.loads((args.assets / "theater/settlements.json").read_text(encoding="utf8"))}
    g_settlements = {s["name"]: s for s in json.loads((args.assets / "global/settlements.json").read_text(encoding="utf8"))}
    opening = json.loads((args.assets / "theater/opening.json").read_text(encoding="utf8"))
    centers = [int(x) for x in (args.assets / "theater/command-centers.txt").read_text(encoding="ascii").split()]
    if len(opening) != 32 or len(centers) != 19:
        raise AssertionError(f"Expected 32 openings and 19 theater centers, got {len(opening)} / {len(centers)}")

    # Parse scenario buildings to inspect bridge masks along rivers on both 3205 and 1805.
    def parse_bridges(blob: bytes, cc: int, w: int, h: int, bc: int) -> dict[int, tuple[int, int]]:
        off0 = 72 + cc * 180 + w * h
        out = {}
        for i in range(bc):
            off = off0 + i * 16
            tile = struct.unpack_from("<h", blob, off)[0]
            out[tile] = (blob[off + 4], blob[off + 12])
        return out

    buildings = parse_bridges(btl, country_count, width, height, building_count)
    g_buildings = parse_bridges(g_btl, g_cc, g_w, g_h, g_bc)
    t_bridge_tiles = sum(1 for _, mask in buildings.values() if mask != 0)
    g_bridge_tiles = sum(1 for _, mask in g_buildings.values() if mask != 0)
    if t_bridge_tiles <= g_bridge_tiles:
        raise AssertionError(f"Expected additional theater river bridges beyond 1805 global map ({g_bridge_tiles} -> {t_bridge_tiles})")

    def tile_of(name: str) -> int:
        tile = settlements.get(name, {}).get("tile")
        if tile is None:
            raise AssertionError(f"Missing settlement tile on theater board: {name}")
        return int(tile)

    def g_tile_of(name: str) -> int | None:
        t = g_settlements.get(name, {}).get("tile")
        return int(t) if t is not None else None

    # Verify new Batch 1 depth cities added ONLY on 3205 theater map (absent from 1805 global map), plus restored Toulon.
    batch1_added = (
        "科布伦茨", "南锡", "贝桑松", "阿莱桑德里亚", "维罗纳",
        "克拉根福", "特伦托", "布雷西亚", "库尔", "茨维考",
    )
    for city in batch1_added:
        if g_tile_of(city) is not None:
            raise AssertionError(f"Depth city {city} was already in 1805 global map")
        _ = tile_of(city)
    _ = tile_of("土伦")

    # 1. Verify Rhine-Low Countries and Northern Italy-Alps corridors have distinct non-crowded spacing
    # and preserve all existing Danube/Paris/Haiti key anchors.
    anchored_ids = {
        "巴黎": 6572,
        "林茨": 6806,
        "乌尔姆": 6797,
        "莱凯": 20992,
    }
    for name, expected_tile in anchored_ids.items():
        if tile_of(name) != expected_tile:
            raise AssertionError(f"Regression in key anchor tile for {name}: expected {expected_tile}, got {tile_of(name)}")

    # Minimum spacing checks across Batch 1 corridors (§3.3 depth without 1-hex jamming or dead-turn voids).
    corridor_checks = [
        ("巴黎", "兰斯", 2, 5),
        ("兰斯", "梅斯", 2, 4),
        ("梅斯", "南锡", 1, 3),
        ("南锡", "斯特拉斯堡", 2, 4),
        ("巴黎", "布鲁塞尔", 4, 8),
        ("布鲁塞尔", "海牙", 2, 5),
        ("里昂", "贝桑松", 2, 5),
        ("里昂", "都灵", 2, 5),
        ("都灵", "阿莱桑德里亚", 1, 3),
        ("阿莱桑德里亚", "米兰", 1, 3),
        ("都灵", "米兰", 2, 4),
        ("米兰", "布雷西亚", 2, 4),
        ("布雷西亚", "维罗纳", 1, 3),
        ("米兰", "曼托瓦", 2, 5),
        ("曼托瓦", "维罗纳", 1, 3),
        ("维罗纳", "威尼斯", 2, 4),
        ("曼托瓦", "威尼斯", 3, 6),
        ("威尼斯", "克拉根福", 4, 8),
        ("克拉根福", "格拉茨", 2, 5),
        ("威尼斯", "格拉茨", 6, 12),
        ("格拉茨", "维也纳", 3, 6),
        ("苏黎世", "库尔", 1, 4),
        ("库尔", "因斯布鲁克", 2, 6),
        ("莱比锡", "茨维考", 1, 3),
        ("马赛", "土伦", 1, 3),
        ("米兰", "维也纳", 16, 26),
        ("乌尔姆", "维也纳", 12, 18),
    ]
    summary_lines = ["corridor\ta\tb\thex_dist_1805\thex_dist_3205\tinf_turns(2h/t)\tcav_turns(4h/t)"]
    shifted_corridors = 0
    for a, b, lo, hi in corridor_checks:
        ta, tb = tile_of(a), tile_of(b)
        d = hex_dist(ta, tb, width)
        if not (lo <= d <= hi):
            raise AssertionError(f"Corridor {a}->{b} distance {d} outside calibrated Batch 1 depth [{lo}, {hi}]")
        ga, gb = g_tile_of(a), g_tile_of(b)
        gd = str(hex_dist(ga, gb, width)) if ga is not None and gb is not None else "new"
        if gd != "new" and int(gd) != d:
            shifted_corridors += 1
        summary_lines.append(f"{a}->{b}\t{ta}\t{tb}\t{gd}\t{d}\t{(d + 1) // 2}\t{(d + 3) // 4}")
    if shifted_corridors < 4:
        raise AssertionError(f"Expected >= 4 widened/shifted Batch 1 corridors vs 1805, got {shifted_corridors}")

    # Verify Rhine barrier & Mainz crossing exist cleanly in theater world.bin / buildings.
    mainz = tile_of("美因茨")
    mainz_bridge = buildings.get(mainz, (255, 0))[1]
    if world_bin[16 + mainz * 12 + 8] == 0 or mainz_bridge == 0:
        raise AssertionError(f"Mainz ({mainz}) lacks Rhine river/pontoon bridge edge")

    # Verify land connectivity across Po/Italy->Austria without water/barrier deadlock.
    def land_bfs_reachable(src: int, dst: int) -> bool:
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
                if nb in visited or world_bin[16 + nb * 12] == 1:
                    continue
                visited.add(nb)
                q.append(nb)
        return False

    for a, b in (("巴黎", "阿姆斯特丹"), ("里昂", "米兰"), ("米兰", "维罗纳"), ("维罗纳", "克拉根福"), ("米兰", "维也纳"), ("斯特拉斯堡", "科布伦茨"), ("斯特拉斯堡", "维也纳")):
        if not land_bfs_reachable(tile_of(a), tile_of(b)):
            raise AssertionError(f"Broken land connectivity in Batch 1 corridor: {a} -> {b}")

    # 2. Verify Batavian Republic (ned, seat 5) & Kingdom of Italy (koi) can start and play real commands cleanly.
    koi_seat = next(i for i, entry in enumerate(opening) if entry.get("country") == "koi")
    for label, seat, cmd in (
        ("ned-batch1", 5, "frame start 4847 4848\nnext\nframe r2 4847 4848"),
        ("koi-batch1", koi_seat, f"frame start {tile_of('米兰')} {tile_of('博洛尼亚')}\nnext\nframe r2 {tile_of('米兰')} {tile_of('博洛尼亚')}"),
    ):
        script = args.output / f"{label}.txt"
        script.write_text(cmd + "\n", encoding="ascii")
        dest = args.output / label
        res = subprocess.run(
            [str(args.game), "world-scene", str(args.assets), str(seat), "1815", str(script), str(dest), "world1805-theater.btl"],
            text=True, capture_output=True,
        )
        if res.returncode != 0:
            raise RuntimeError(f"Batch 1 opening test failed for {label} (seat {seat}):\n{res.stderr}")
        with (dest / "observations.tsv").open(encoding="utf8", newline="") as stream:
            obs = {row["frame"]: row for row in csv.DictReader(stream, delimiter="\t")}
        if obs["r2"]["round"] != "2":
            raise AssertionError(f"{label} did not advance cleanly to round 2")

    (args.output / "batch1-depth-metrics.tsv").write_text("\n".join(summary_lines) + "\n", encoding="utf8")
    print(f"Batch 1 regional depth passed: Rhine-Low Countries & N.Italy-Alps verified across {len(corridor_checks)} corridors, Mainz bridge, and live KOI/NED openings.")


if __name__ == "__main__":
    main()
