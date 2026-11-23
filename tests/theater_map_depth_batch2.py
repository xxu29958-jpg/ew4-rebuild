"""Audit W1 Batch 2 regional depth (Iberia & Poland-East Prussia-West Russia) and live openings for spa/rus/pru/por."""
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
    settlements = {s["name"]: s for s in json.loads((args.assets / "theater/settlements.json").read_text(encoding="utf8"))}
    g_settlements = {s["name"]: s for s in json.loads((args.assets / "global/settlements.json").read_text(encoding="utf8"))}
    opening = json.loads((args.assets / "theater/opening.json").read_text(encoding="utf8"))
    centers = [int(x) for x in (args.assets / "theater/command-centers.txt").read_text(encoding="ascii").split()]
    if len(opening) != 32 or len(centers) != 19:
        raise AssertionError(f"Expected 32 openings and 19 theater centers, got {len(opening)} / {len(centers)}")

    def tile_of(name: str) -> int:
        tile = settlements.get(name, {}).get("tile")
        if tile is None:
            raise AssertionError(f"Missing Batch 2 settlement tile on theater board: {name}")
        return int(tile)

    def g_tile_of(name: str) -> int | None:
        t = g_settlements.get(name, {}).get("tile")
        return int(t) if t is not None else None

    for city in (
        "巴达霍斯", "布尔戈斯", "潘普洛纳", "法鲁",
        "格罗德诺", "莫吉廖夫", "布列斯特", "卢布林",
        "科尔贝格", "卡尔马", "奥尔堡",
    ):
        if g_tile_of(city) is not None:
            raise AssertionError(f"Batch 2 depth city {city} was already in 1805 global map")
        _ = tile_of(city)

    # Verify Iberia and Prussia/Poland/Western Russia strategic corridors including new depth cities.
    corridor_checks = [
        # Iberia (15 corridors)
        ("波尔多", "图卢兹", 2, 6),
        ("图卢兹", "巴塞罗那", 4, 8),
        ("巴塞罗那", "萨拉戈萨", 2, 6),
        ("萨拉戈萨", "潘普洛纳", 1, 4),
        ("萨拉戈萨", "马德里", 4, 8),
        ("马德里", "布尔戈斯", 2, 5),
        ("波尔多", "巴利亚多利德", 7, 13),
        ("巴利亚多利德", "马德里", 2, 5),
        ("巴利亚多利德", "波尔图", 3, 7),
        ("波尔图", "科英布拉", 2, 5),
        ("科英布拉", "里斯本", 2, 6),
        ("里斯本", "巴达霍斯", 2, 5),
        ("巴达霍斯", "马德里", 3, 7),
        ("里斯本", "塞维利亚", 3, 7),
        ("塞维利亚", "法鲁", 2, 5),
        ("马德里", "瓦伦西亚", 4, 8),
        ("瓦伦西亚", "巴塞罗那", 4, 8),
        # Prussia - Poland - Western Russia - Baltic - Scandinavia (19 corridors)
        ("柏林", "库斯特林", 2, 5),
        ("库斯特林", "波森", 3, 7),
        ("波森", "华沙", 3, 7),
        ("柏林", "斯德丁", 2, 5),
        ("斯德丁", "科尔贝格", 2, 6),
        ("科尔贝格", "但泽", 3, 7),
        ("斯德丁", "但泽", 6, 12),
        ("但泽", "柯尼斯堡", 2, 4),
        ("卡尔斯克鲁纳船坞", "卡尔马", 1, 3),
        ("卡尔马", "斯德哥尔摩", 4, 8),
        ("奥胡斯", "奥尔堡", 1, 4),
        ("库斯特林", "布雷斯劳", 4, 8),
        ("布雷斯劳", "克拉科夫", 4, 8),
        ("华沙", "卢布林", 1, 4),
        ("华沙", "比亚韦斯托克", 2, 5),
        ("比亚韦斯托克", "布列斯特", 1, 4),
        ("比亚韦斯托克", "明斯克", 3, 7),
        ("明斯克", "莫吉廖夫", 2, 5),
        ("莫吉廖夫", "莫斯科", 5, 10),
        ("明斯克", "莫斯科", 8, 13),
    ]
    summary_lines = ["corridor\ta\tb\thex_dist_1805\thex_dist_3205\tinf_turns(2h/t)\tcav_turns(4h/t)"]
    shifted_coords = 0
    for a, b, lo, hi in corridor_checks:
        ta, tb = tile_of(a), tile_of(b)
        d = hex_dist(ta, tb, width)
        if not (lo <= d <= hi):
            raise AssertionError(f"Batch 2 corridor {a}->{b} distance {d} outside [{lo}, {hi}]")
        ga, gb = g_tile_of(a), g_tile_of(b)
        gd = str(hex_dist(ga, gb, width)) if ga is not None and gb is not None else "new"
        if ga is not None and ga != ta:
            shifted_coords += 1
        summary_lines.append(f"{a}->{b}\t{ta}\t{tb}\t{gd}\t{d}\t{(d + 1) // 2}\t{(d + 3) // 4}")
    if shifted_coords < 8:
        raise AssertionError(f"Expected >= 8 projected coordinate shifts in Batch 2 vs 1805, got {shifted_coords}")

    # Verify coastal fortress/port Cadiz (加的斯) sea tile next to Seville & Malaga land corridor.
    cadiz = tile_of("加的斯")
    if world_bin[16 + cadiz * 12] != 1 or hex_dist(tile_of("塞维利亚"), cadiz, width) > 2:
        raise AssertionError(f"Unexpected Cadiz coastal port placement at tile {cadiz}")
    sev_mal = hex_dist(tile_of("塞维利亚"), tile_of("马拉加"), width)
    if not (2 <= sev_mal <= 4):
        raise AssertionError(f"Unexpected Seville->Malaga coastal land corridor distance: {sev_mal}")

    # Verify continuous land connectivity across Iberia and Poland-Russia plains without broken terrain locks.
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

    for a, b in (
        ("波尔多", "里斯本"),
        ("里斯本", "巴达霍斯"),
        ("波尔多", "马拉加"),
        ("里斯本", "巴塞罗那"),
        ("柏林", "莫斯科"),
        ("明斯克", "莫吉廖夫"),
        ("柏林", "柯尼斯堡"),
        ("华沙", "克拉科夫"),
    ):
        if not land_bfs_reachable(tile_of(a), tile_of(b)):
            raise AssertionError(f"Broken land connectivity in Batch 2 corridor: {a} -> {b}")

    # Verify live world-scene openings for Spain (3), Russia (4), Prussia (6), Portugal (9).
    for label, seat, city_a, city_b in (
        ("spa-batch2", 3, "马德里", "巴塞罗那"),
        ("rus-batch2", 4, "明斯克", "莫斯科"),
        ("pru-batch2", 6, "柏林", "柯尼斯堡"),
        ("por-batch2", 9, "里斯本", "波尔图"),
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
            raise RuntimeError(f"Batch 2 opening failed for {label} (seat {seat}):\n{res.stderr}")
        with (dest / "observations.tsv").open(encoding="utf8", newline="") as stream:
            obs = {row["frame"]: row for row in csv.DictReader(stream, delimiter="\t")}
        if obs["r2"]["round"] != "2":
            raise AssertionError(f"{label} did not advance cleanly to round 2")

    (args.output / "batch2-depth-metrics.tsv").write_text("\n".join(summary_lines) + "\n", encoding="utf8")
    print(f"Batch 2 regional depth passed: Iberia & Poland-Prussia-Russia verified across {len(corridor_checks)} corridors and 4 live openings.")


if __name__ == "__main__":
    main()
