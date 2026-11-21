#!/usr/bin/env python3
"""Compile real Natural Earth vector geography + 1805 geopolitics into a versioned v3 global world.

Outputs:
  1) <out_dir>/global_world_<W>x<H>.ewg3 : Authoritative v3 C++ binary world state
  2) <out_dir>/global_relief_<W>x<H>.png : 2048x1024 GPU cartographic data texture
       R = terrain elevation / hillshade height (0..255)
       G = moisture / biome blend (0..255)
       B = smoothed signed coastal SDF (128 = shoreline, >128 inland, <128 bathymetric sea depth)
       A = vector rivers, roads & sea-lane highlights mask
  3) <preview_png> (optional): human-inspectable political + relief composite preview
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter

_TOOLS_DIR = Path(__file__).resolve().parent
if str(_TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(_TOOLS_DIR))
from world_binary import encode_world
from world_geography import FocalProjection, _point_in_poly, _dist_seg, _fbm, _hash2
from global_1805_catalog import PROVINCE_SEEDS_EN, build_1805_corps


from world_1805_setup import (
    COUNTRIES_1805, TAG_TO_ID, HUBS_1805, SEA_LANES_1805, STRAITS_1805,
    MOUNTAIN_SPINES, MODERN_ISO_TO_1805, _override_1805_country,
)


def compile_world(geodata_dir: Path, out_dir: Path, width: int, height: int, preview_path: Path | None) -> dict:
    out_dir.mkdir(parents=True, exist_ok=True)
    proj = FocalProjection()

    tex_w = 2048
    tex_h = 1024

    # 1. Rasterize High-Res Land Mask from ne_50m_land.geojson minus ne_50m_lakes.geojson
    land_img = Image.new("L", (tex_w, tex_h), 0)
    draw_land = ImageDraw.Draw(land_img)

    def draw_geojson_polys(draw_obj: ImageDraw.ImageDraw, gj_path: Path, fill_val: int) -> None:
        gj = json.loads(gj_path.read_text(encoding="utf-8"))
        for feat in gj["features"]:
            geom = feat["geometry"]
            if not geom:
                continue
            polys = [geom["coordinates"]] if geom["type"] == "Polygon" else geom["coordinates"]
            for poly in polys:
                outer = poly[0]
                if len(outer) < 3:
                    continue
                pts = []
                prev_u = None
                crosses_seam = False
                for lon, lat in outer:
                    u = proj.lon_to_u(lon)
                    v = proj.lat_to_v(lat)
                    if prev_u is not None and abs(u - prev_u) > 0.5:
                        crosses_seam = True
                    prev_u = u
                    pts.append((u * tex_w, v * tex_h))
                if not crosses_seam:
                    draw_obj.polygon(pts, fill=fill_val)
                else:
                    # Wrap polygons crossing antimeridian onto both left and right extensions
                    for shift_x in (0.0, -tex_w, tex_w):
                        wrapped = []
                        anchor = None
                        for x, y in pts:
                            if anchor is None:
                                anchor = x
                            dx = x - anchor
                            if dx > tex_w * 0.5:
                                x -= tex_w
                            elif dx < -tex_w * 0.5:
                                x += tex_w
                            anchor = x
                            wrapped.append((x + shift_x, y))
                        draw_obj.polygon(wrapped, fill=fill_val)

    draw_geojson_polys(draw_land, geodata_dir / "ne_50m_land.geojson", 255)
    draw_geojson_polys(draw_land, geodata_dir / "ne_50m_lakes.geojson", 0)

    # 2. Compute smooth Coastal SDF + Bathymetry in C-speed via Pillow multi-scale blur!
    blur_coast_tight = land_img.filter(ImageFilter.GaussianBlur(radius=2.2))
    blur_coast_med = land_img.filter(ImageFilter.GaussianBlur(radius=8.5))
    blur_coast_wide = land_img.filter(ImageFilter.GaussianBlur(radius=24.0))
    land_bytes = land_img.tobytes()
    b_tight = blur_coast_tight.tobytes()
    b_med = blur_coast_med.tobytes()
    b_wide = blur_coast_wide.tobytes()

    # 3. Rasterize major rivers at 2x supersampling (4096x2048) then downsample so curves have zero Bresenham beading!
    ss_w, ss_h = tex_w * 2, tex_h * 2
    river_ss = Image.new("L", (ss_w, ss_h), 0)
    draw_river = ImageDraw.Draw(river_ss)
    rivers_gj = json.loads((geodata_dir / "ne_50m_rivers_lake_centerlines.geojson").read_text(encoding="utf-8"))
    for feat in rivers_gj["features"]:
        props = feat.get("properties") or {}
        if float(props.get("scalerank", 99)) > 5.5:
            continue
        geom = feat["geometry"]
        if not geom:
            continue
        lines = [geom["coordinates"]] if geom["type"] == "LineString" else geom["coordinates"]
        for line in lines:
            pts = []
            prev_u = None
            for lon, lat in line:
                u = proj.lon_to_u(lon)
                v = proj.lat_to_v(lat)
                if prev_u is not None and abs(u - prev_u) > 0.5:
                    if len(pts) >= 2:
                        draw_river.line(pts, fill=255, width=2)
                    pts = []
                prev_u = u
                pts.append((u * ss_w, v * ss_h))
            if len(pts) >= 2:
                draw_river.line(pts, fill=255, width=2)

    river_blur = river_ss.filter(ImageFilter.GaussianBlur(radius=2.4)).resize((tex_w, tex_h), Image.Resampling.BICUBIC)
    river_bytes = river_blur.tobytes()

    # 4. Rasterize San10-style Inter-City Imperial Roads at 2x supersampling (only connecting major Cities/Capitals/Ports!)
    road_ss = Image.new("L", (ss_w, ss_h), 0)
    draw_road = ImageDraw.Draw(road_ss)
    road_hubs = [
        (idx_r, h[4], h[5], h[2], h[6], h[9])
        for idx_r, h in enumerate(HUBS_1805)
        if h[9] or h[6] == 0 or (h[6] in (2, 3) and h[7] >= 4)
    ]
    drawn_edges = set()
    for i_a, lon_a, lat_a, reg_a, kind_a, cap_a in road_hubs:
        cands_r = []
        for i_b, lon_b, lat_b, reg_b, kind_b, cap_b in road_hubs:
            if i_a == i_b:
                continue
            dlon = abs(lon_a - lon_b)
            if dlon > 180.0:
                dlon = 360.0 - dlon
            dlat = abs(lat_a - lat_b)
            dist_deg = math.hypot(dlon * math.cos(math.radians(0.5 * (lat_a + lat_b))), dlat)
            max_d = 9.2 if (cap_a or cap_b) else 6.8
            if 1.8 <= dist_deg <= max_d:
                cands_r.append((dist_deg, i_b, lon_b, lat_b))
        cands_r.sort(key=lambda x: x[0])
        max_links = 3 if cap_a else 2
        links_made = 0
        for dist_deg, i_b, lon_b, lat_b in cands_r:
            if links_made >= max_links:
                break
            edge_key = (min(i_a, i_b), max(i_a, i_b))
            if edge_key in drawn_edges:
                links_made += 1
                continue
            ua, va = proj.lon_to_u(lon_a), proj.lat_to_v(lat_a)
            ub, vb = proj.lon_to_u(lon_b), proj.lat_to_v(lat_b)
            if abs(ua - ub) > 0.35:
                continue
            on_land_ok = True
            for t_step in (0.2, 0.4, 0.5, 0.6, 0.8):
                um = ua + (ub - ua) * t_step
                vm = va + (vb - va) * t_step
                mx = min(tex_w - 1, max(0, int(um * tex_w)))
                my = min(tex_h - 1, max(0, int(vm * tex_h)))
                if land_bytes[my * tex_w + mx] < 128:
                    on_land_ok = False
                    break
            if not on_land_ok:
                continue
            drawn_edges.add(edge_key)
            links_made += 1
            ax, ay = ua * ss_w, va * ss_h
            bx, by = ub * ss_w, vb * ss_h
            dx_r, dy_r = bx - ax, by - ay
            len_r = max(1.0, math.hypot(dx_r, dy_r))
            nx_r, ny_r = -dy_r / len_r, dx_r / len_r
            bend = (((i_a * 7 + i_b * 13) % 9) - 4) * 0.028 * len_r
            cx_r, cy_r = 0.5 * (ax + bx) + nx_r * bend, 0.5 * (ay + by) + ny_r * bend
            curve_pts = []
            for k_s in range(13):
                ts = k_s / 12.0
                omt = 1.0 - ts
                px_r = omt * omt * ax + 2.0 * omt * ts * cx_r + ts * ts * bx
                py_r = omt * omt * ay + 2.0 * omt * ts * cy_r + ts * ts * by
                curve_pts.append((px_r, py_r))
            draw_road.line(curve_pts, fill=255, width=2)
    road_blur = road_ss.filter(ImageFilter.GaussianBlur(radius=2.2)).resize((tex_w, tex_h), Image.Resampling.BICUBIC)
    road_bytes = road_blur.tobytes()

    sealane_img = Image.new("L", (tex_w, tex_h), 0)
    draw_lane = ImageDraw.Draw(sealane_img)
    for route in SEA_LANES_1805:
        pts = []
        prev_u = None
        for lon, lat in route:
            u = proj.lon_to_u(lon)
            v = proj.lat_to_v(lat)
            if prev_u is not None and abs(u - prev_u) > 0.5 and len(pts) >= 2:
                draw_lane.line(pts, fill=255, width=3)
                pts = []
            prev_u = u
            pts.append((u * tex_w, v * tex_h))
        if len(pts) >= 2:
            draw_lane.line(pts, fill=255, width=3)
    sealane_bytes = sealane_img.tobytes()

    # 5. Pre-bake Orographic Elevation Field on coarse 512x256 grid then bilinearly mix with FBM at 2048x1024!
    # Coarse grid keeps O(W*H*spines) instant (<0.2s in Python!)
    coarse_w, coarse_h = 512, 256
    coarse_elev = [0.0] * (coarse_w * coarse_h)
    proj_spines = []
    for lon0, lat0, lon1, lat1, wdeg, h01 in MOUNTAIN_SPINES:
        u0, v0 = proj.lon_to_u(lon0) * coarse_w, proj.lat_to_v(lat0) * coarse_h
        u1, v1 = proj.lon_to_u(lon1) * coarse_w, proj.lat_to_v(lat1) * coarse_h
        if abs(u1 - u0) > coarse_w * 0.5:
            continue
        rw = max(2.2, wdeg * 2.1)
        proj_spines.append((u0, v0, u1, v1, rw, h01))

    for y in range(coarse_h):
        v = y / (coarse_h - 1)
        lat = proj.v_to_lat(v)
        # Skip extreme south sea
        for x in range(coarse_w):
            u = x / coarse_w
            e = 0.0
            for u0, v0, u1, v1, rw, h01 in proj_spines:
                if abs(y - 0.5 * (v0 + v1)) > rw * 3.0 + abs(v1 - v0):
                    continue
                d = _dist_seg(x, y, u0, v0, u1, v1)
                if d < rw * 2.5:
                    falloff = math.exp(-(d * d) / (rw * rw)) * h01
                    if falloff > e:
                        e = falloff
            coarse_elev[y * coarse_w + x] = e

    # Upsample coarse_elev into a crisp Image and compose 2048x1024 RGBA texture
    elev_coarse_img = Image.frombytes("L", (coarse_w, coarse_h), bytes(int(min(255, max(0, v * 255))) for v in coarse_elev))
    elev_hires = elev_coarse_img.resize((tex_w, tex_h), Image.Resampling.BICUBIC).tobytes()

    rgba = bytearray(tex_w * tex_h * 4)
    for y in range(tex_h):
        row_off = y * tex_w
        lat_v = y / (tex_h - 1)
        for x in range(tex_w):
            idx = row_off + x
            is_land = land_bytes[idx] >= 128
            inland_soft = (b_tight[idx] * 0.58 + b_med[idx] * 0.27 + b_wide[idx] * 0.15) / 255.0
            # Continuous anti-aliased Coastal SDF channel B (no binary step at land_bytes[idx]!)
            sdf = int(min(255, max(0, round(b_tight[idx] * 0.64 + b_med[idx] * 0.22 + b_wide[idx] * 0.14))))

            # Elevation R: continuous across shore/lakes so normal-map hillshade never produces black lake cliffs!
            n1 = _fbm(x * 0.022, y * 0.022, 4)
            ridge = 1.0 - abs(n1 * 2.0 - 1.0)
            base_orog = elev_hires[idx] / 255.0
            h_val = 0.12 + 0.22 * inland_soft + 0.55 * base_orog + (0.28 * base_orog + 0.10) * (ridge * ridge)
            r_ch = min(255, max(25, int(h_val * 240.0)))

            # Moisture/Biome G: latitude arid belts + coastal humidity + noise
            abs_lat = abs(proj.v_to_lat(lat_v))
            arid_belt = math.exp(-((abs_lat - 25.0) / 10.0) ** 2)
            moisture = 0.62 + 0.25 * (1.0 - inland_soft) - 0.55 * arid_belt + (n1 - 0.5) * 0.35
            g_ch = min(255, max(0, int(moisture * 255.0)))

            # A channel: 128 = neutral, 129..255 = river intensity, 8..127 on land = San10 Imperial Road, 8..127 on sea = sea lane
            rv = river_bytes[idx]
            rd = road_bytes[idx]
            sl = sealane_bytes[idx]
            if rv > 20 and is_land:
                a_ch = 129 + min(126, int(rv * 0.52))
            elif rd > 18 and is_land:
                a_ch = 127 - min(119, int(rd * 0.50))
            elif sl > 24 and not is_land:
                a_ch = 127 - min(119, sl // 2)
            else:
                a_ch = 128

            p = idx * 4
            rgba[p] = r_ch
            rgba[p + 1] = g_ch
            rgba[p + 2] = sdf
            rgba[p + 3] = a_ch

    relief_name = f"global_relief_{width}x{height}.png"
    relief_img = Image.frombytes("RGBA", (tex_w, tex_h), bytes(rgba))
    relief_img.save(out_dir / relief_name, optimize=True)

    # 6. Build Country Lookup Spatial Index from ne_110m_admin_0_countries.geojson
    countries_gj = json.loads((geodata_dir / "ne_110m_admin_0_countries.geojson").read_text(encoding="utf-8"))
    country_polys = []
    for feat in countries_gj["features"]:
        props = feat["properties"]
        iso = props.get("ADM0_A3") or props.get("ISO_A3") or ""
        tag = MODERN_ISO_TO_1805.get(iso)
        geom = feat["geometry"]
        if not geom:
            continue
        polys = [geom["coordinates"]] if geom["type"] == "Polygon" else geom["coordinates"]
        for poly in polys:
            ring = poly[0]
            xs = [pt[0] for pt in ring]
            ys = [pt[1] for pt in ring]
            country_polys.append((min(xs), min(ys), max(xs), max(ys), poly, tag))

    def lookup_1805_country(lon: float, lat: float) -> int:
        base_tag = None
        for minx, miny, maxx, maxy, poly, tag in country_polys:
            if minx <= lon <= maxx and miny <= lat <= maxy:
                if _point_in_poly(lon, lat, poly):
                    base_tag = tag
                    break
        return _override_1805_country(lon, lat, base_tag)

    # 7. Sample W x H hex tiles cleanly from baked continuous fields + country polygons
    tile_count = width * height
    tiles = []  # tuples of (terrain_id, elev_q, flags, strait_id, prov_id, sov, ctrl, cont, clim, area_idx, road_cost)
    is_land_grid = bytearray(tile_count)
    river_grid = bytearray(tile_count)
    sealane_grid = bytearray(tile_count)
    elev_grid = bytearray(tile_count)
    moist_grid = bytearray(tile_count)
    sov_grid = [-1] * tile_count
    lon_lat_grid = []

    for row in range(height):
        for col in range(width):
            tid = row * width + col
            u, v = proj.hex_center_uv(col, row, width, height)
            lon = proj.u_to_lon(u)
            lat = proj.v_to_lat(v)
            lon_lat_grid.append((lon, lat))
            tx = min(tex_w - 1, max(0, int(u * tex_w)))
            ty = min(tex_h - 1, max(0, int(v * tex_h)))
            p = (ty * tex_w + tx) * 4
            r_ch = rgba[p]
            g_ch = rgba[p + 1]
            a_ch = rgba[p + 3]
            land = land_bytes[ty * tex_w + tx] >= 128
            is_land_grid[tid] = 1 if land else 0
            elev_grid[tid] = r_ch
            moist_grid[tid] = g_ch
            if a_ch >= 129 and land:
                river_grid[tid] = 1
            elif a_ch < 128 and not land:
                sealane_grid[tid] = 1

            if land:
                sov_grid[tid] = lookup_1805_country(lon, lat)

    # Ensure coastal ports snap to coastal land hexes and hubs stay well-spaced on land
    def has_sea_neighbor(tid: int) -> bool:
        c0_h, r0_h = tid % width, tid // width
        s0_h = r0_h & 1
        for dc_h, dr_h in ((1, 0), (s0_h, 1), (s0_h - 1, 1), (-1, 0), (s0_h - 1, -1), (s0_h, -1)):
            nr_h = r0_h + dr_h
            if 0 <= nr_h < height and not is_land_grid[nr_h * width + ((c0_h + dc_h) % width)]:
                return True
        return False

    def touches_used_hub(tid: int) -> bool:
        c0_h, r0_h = tid % width, tid // width
        s0_h = r0_h & 1
        for dc_h, dr_h in ((1, 0), (s0_h, 1), (s0_h - 1, 1), (-1, 0), (s0_h - 1, -1), (s0_h, -1)):
            nr_h = r0_h + dr_h
            if 0 <= nr_h < height and (nr_h * width + ((c0_h + dc_h) % width)) in used_tiles:
                return True
        return False

    hub_resolved = []
    used_tiles = set()
    for idx_h, hub in enumerate(HUBS_1805):
        zh, en, reg, stag, lon, lat, kind, lvl, mkt, is_cap, is_piv, garr = hub
        c0, r0 = proj.to_hex(lon, lat, width, height)
        best_t = r0 * width + c0
        need_port = kind == 3
        ideal = is_land_grid[best_t] and (best_t not in used_tiles) and (not touches_used_hub(best_t)) and (not need_port or has_sea_neighbor(best_t))
        if not ideal:
            best_score = 10**9
            cand_best = best_t
            for rad in range(0, 5):
                for dr in range(-rad, rad + 1):
                    rr = r0 + dr
                    if rr < 0 or rr >= height:
                        continue
                    for dc in range(-rad, rad + 1):
                        cc = (c0 + dc) % width
                        tt = rr * width + cc
                        if not is_land_grid[tt] or tt in used_tiles:
                            continue
                        score = abs(dr) + abs(dc)
                        if need_port and not has_sea_neighbor(tt):
                            score += 24
                        if touches_used_hub(tt):
                            score += 12
                        if score < best_score:
                            best_score = score
                            cand_best = tt
            if best_score < 10**9:
                best_t = cand_best
            else:
                # Fallback for isolated tiny oceanic islands (e.g. Malta/Mauritius/St. Helena)
                if best_t in used_tiles:
                    for dc, dr in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                        nr = min(height - 1, max(0, r0 + dr))
                        tt = nr * width + ((c0 + dc) % width)
                        if tt not in used_tiles:
                            best_t = tt
                            break
                is_land_grid[best_t] = 1
        used_tiles.add(best_t)
        sov_id = TAG_TO_ID[stag]
        sov_grid[best_t] = sov_id
        # Paint small sovereign halo around tiny islands / fortified bases
        shift = best_t // width & 1
        c_b, r_b = best_t % width, best_t // width
        for dc, dr in ((1, 0), (shift, 1), (shift - 1, 1), (-1, 0), (shift - 1, -1), (shift, -1)):
            nr = r_b + dr
            if 0 <= nr < height:
                nt = nr * width + ((c_b + dc) % width)
                if is_land_grid[nt] and sov_grid[nt] < 0:
                    sov_grid[nt] = sov_id
        hub_resolved.append((idx_h, best_t, sov_id, hub))

    # Decoupled Strategic Provinces (~106 macro-provinces) vs EW4-density Tactical Hubs (~640 nodes)
    provinces = []
    hub_to_prov_id: dict[int, int] = {}
    for idx_h, best_t, sov_id, hub in hub_resolved:
        zh, en, reg, stag, lon, lat, kind, lvl, mkt, is_cap, is_piv, garr = hub
        if is_cap or en in PROVINCE_SEEDS_EN:
            pid = len(provinces)
            hub_to_prov_id[idx_h] = pid
            provinces.append((pid, zh, en, reg, sov_id, best_t, 120 + lvl * 30))

    prov_by_country: dict[int, list[tuple[int, int, int]]] = {}
    for pid, _, _, _, cid, ptile, _ in provinces:
        prov_by_country.setdefault(cid, []).append((pid, ptile % width, ptile // width))

    prov_grid = [-1] * tile_count
    area_grid = [-1] * tile_count
    for idx_h, best_t, sov_id, _ in hub_resolved:
        area_grid[best_t] = idx_h
        if idx_h in hub_to_prov_id:
            prov_grid[best_t] = hub_to_prov_id[idx_h]

    def wrapped_d2(c1: int, r1: int, c2: int, r2: int) -> int:
        dc = abs(c1 - c2)
        if dc > width // 2:
            dc = width - dc
        dr = r1 - r2
        return dc * dc + dr * dr

    for row in range(height):
        for col in range(width):
            tid = row * width + col
            if not is_land_grid[tid]:
                continue
            if prov_grid[tid] >= 0:
                continue
            cid = sov_grid[tid]
            candidates = prov_by_country.get(cid)
            if not candidates:
                candidates = [(pid, ptile % width, ptile // width) for pid, _, _, _, _, ptile, _ in provinces]
            best_pid = candidates[0][0]
            best_d = 10**9
            for pid, pc, pr in candidates:
                d = wrapped_d2(col, row, pc, pr)
                if d < best_d:
                    best_d = d
                    best_pid = pid
            prov_grid[tid] = best_pid
            # Fill unclaimed inland wasteland tiles near sovereign provinces cleanly
            if cid < 0 and best_d <= 36:
                sov_grid[tid] = provinces[best_pid][4]

    hub_prov_ids: dict[int, int] = {}
    for idx_h, best_t, sov_id, _ in hub_resolved:
        if idx_h in hub_to_prov_id:
            hub_prov_ids[idx_h] = hub_to_prov_id[idx_h]
            continue
        p_tid = prov_grid[best_t]
        if p_tid >= 0 and provinces[p_tid][4] == sov_id:
            hub_prov_ids[idx_h] = p_tid
        else:
            cands = prov_by_country.get(sov_id)
            if cands:
                hc, hr = best_t % width, best_t // width
                hub_prov_ids[idx_h] = min(cands, key=lambda x: wrapped_d2(hc, hr, x[1], x[2]))[0]
            else:
                hub_prov_ids[idx_h] = max(0, p_tid)
            prov_grid[best_t] = hub_prov_ids[idx_h]

    # Mark coastal tiles & straits
    strait_tiles: dict[int, int] = {}
    for sid, _, _, _, slon, slat in STRAITS_1805:
        sc, sr = proj.to_hex(slon, slat, width, height)
        strait_tiles[sr * width + sc] = sid

    hub_by_tile = {best_t: (idx_h, hub) for idx_h, best_t, _, hub in hub_resolved}

    for row in range(height):
        for col in range(width):
            tid = row * width + col
            land = is_land_grid[tid] == 1
            lon, lat = lon_lat_grid[tid]
            abs_lat = abs(lat)
            elev = elev_grid[tid]
            moist = moist_grid[tid]
            coastal = False
            shift = row & 1
            for dc, dr in ((1, 0), (shift, 1), (shift - 1, 1), (-1, 0), (shift - 1, -1), (shift, -1)):
                nr = row + dr
                if 0 <= nr < height:
                    nt = nr * width + ((col + dc) % width)
                    if (is_land_grid[nt] == 1) != land:
                        coastal = True
                        break
            if not land:
                terrain_id = 1  # sea
            elif elev >= 166:
                terrain_id = 2  # mountain (Alps, Pyrenees, Carpathians, Himalayas, Andes, Rockies, etc.)
            elif abs_lat >= 55.0 or (elev >= 142 and abs_lat >= 44.0):
                terrain_id = 6  # snow cedar (Scandinavia, N. Russia/Siberia, high alpine snowline)
            elif moist < 86:
                if -120.0 <= lon <= -70.0 and 16.0 <= abs_lat <= 38.0 and _hash2(col * 5, row * 7) > 0.35:
                    terrain_id = 9  # arid cactus (Mexico / SW North America / dry steppes)
                else:
                    terrain_id = 5  # desert sand dunes (Sahara, Arabia, Persia, Gobi, Thar)
            elif elev >= 108:
                terrain_id = 4  # rolling hills (Uplands, Scottish Highlands, Apennines, Balkans, S. China)
            elif moist >= 132 and _hash2(col * 3, row * 5) > 0.24:
                if abs_lat < 27.5:
                    terrain_id = 8  # tropical palm forest (Egypt/Nile, India, SE Asia, Caribbean, Brazil)
                elif 27.5 <= abs_lat <= 44.5 and ((-10.0 <= lon <= 42.0) or (104.0 <= lon <= 142.0)):
                    terrain_id = 7  # broadleaf cypress (Mediterranean Europe & Jiangnan/South China)
                else:
                    terrain_id = 3  # temperate pine forest (France, Germany, Russia, N. China, N. America)
            else:
                terrain_id = 0  # plain
            if tid in hub_by_tile and terrain_id in (1, 2):
                terrain_id = 4  # never place a hub on water or impassable peak

            if abs_lat >= 55.0:
                climate = 4
            elif moist < 84:
                climate = 2
            elif 30.0 <= abs_lat <= 44.0 and -10.0 <= lon <= 45.0:
                climate = 1
            elif abs_lat < 23.0:
                climate = 3
            else:
                climate = 0

            # Continent approx by lon/lat
            if not land:
                cont = 5
            elif lon < -25.0:
                cont = 2
            elif -12.0 <= lon <= 58.0 and lat >= 35.0:
                cont = 0
            elif -20.0 <= lon <= 52.0 and lat < 35.0:
                cont = 3
            elif lon >= 110.0 and lat < -10.0:
                cont = 4
            else:
                cont = 1

            flags = 0x80  # bit7 active
            if coastal:
                flags |= 0x01
            if river_grid[tid]:
                flags |= 0x02
            if sealane_grid[tid]:
                flags |= 0x04
            sid = strait_tiles.get(tid, 0)
            if sid:
                flags |= 0x10
            if tid in hub_by_tile:
                _, hub = hub_by_tile[tid]
                flags |= 0x08  # road node
                if hub[9]:
                    flags |= 0x20
                if hub[10]:
                    flags |= 0x40
            sov = sov_grid[tid] if land else -1
            ctrl = sov
            tiles.append((terrain_id, elev, flags, sid, prov_grid[tid], sov, ctrl, cont, climate, area_grid[tid], 0))

    # Build initial Armies / Navies & Corps grouped around historical capitals / theaters
    # Army units match combat-catalog types: infantry 1..4, cavalry 6..8, artillery 10..11, navy 14..16, garrison 0
    corps_defs = []
    # Find tiles for countries
    hub_tile_map = {hub[1]: (idx_h, best_t, sov_id, hub) for idx_h, best_t, sov_id, hub in hub_resolved}

    occupied_corps_tiles: set[int] = set()

    def hex_nbs(tid: int) -> list[int]:
        c = tid % width
        r = tid // width
        s = r & 1
        out: list[int] = []
        for dc, dr in ((1, 0), (s, 1), (s - 1, 1), (-1, 0), (s - 1, -1), (s, -1)):
            nr = r + dr
            if 0 <= nr < height:
                out.append(nr * width + ((c + dc) % width))
        return out

    def pick_corps_tile(base_t: int, is_navy: bool) -> int:
        if not is_navy and base_t not in occupied_corps_tiles and tiles[base_t][0] != 1:
            occupied_corps_tiles.add(base_t)
            return base_t
        if is_navy:
            # Prefer an adjacent open sea tile right outside the port (leaves city open for garrison!)
            for nb in hex_nbs(base_t):
                if nb not in occupied_corps_tiles and tiles[nb][0] == 1:
                    occupied_corps_tiles.add(nb)
                    return nb
        # BFS outward 1..5 rings to find nearest valid unoccupied hex (never stack two units!)
        visited = {base_t}
        frontier = hex_nbs(base_t)
        for _ring in range(5):
            next_frontier: list[int] = []
            for nb in frontier:
                if nb in visited:
                    continue
                visited.add(nb)
                is_land = tiles[nb][0] != 1
                if nb not in occupied_corps_tiles and ((is_navy and not is_land) or (not is_navy and is_land)):
                    occupied_corps_tiles.add(nb)
                    return nb
                next_frontier.extend(hex_nbs(nb))
            frontier = next_frontier
        occupied_corps_tiles.add(base_t)
        return base_t

    def add_corps(
        tag: str,
        zh: str,
        en: str,
        hub_en: str,
        cmd_id: int,
        cmd_name: str,
        order_kind: int,
        is_navy: bool,
        unit_type: int,
    ) -> None:
        idx_h, best_t, _sov_id, _hub = hub_tile_map[hub_en]
        spawn_t = pick_corps_tile(best_t, is_navy)
        corps_defs.append((TAG_TO_ID[tag], zh, en, spawn_t, cmd_id, cmd_name, order_kind, is_navy, [unit_type]))

    for corp_entry in build_1805_corps():
        add_corps(*corp_entry)
    assert len({c[3] for c in corps_defs}) == len(corps_defs), "Stacked corps detected on compile!"

    buf = encode_world(
        corps_defs=corps_defs,
        height=height,
        hub_prov_ids=hub_prov_ids,
        hub_resolved=hub_resolved,
        proj=proj,
        provinces=provinces,
        tiles=tiles,
        width=width,
    )
    world_name = f"global_world_{width}x{height}.ewg3"
    (out_dir / world_name).write_bytes(buf)

    # Optional visual verification preview composite (political colors + coastal bathymetry + relief)
    if preview_path is not None:
        pw, ph = width * 2, height * 2
        prev = Image.new("RGB", (pw, ph), (20, 46, 72))
        px = prev.load()
        for r in range(height):
            for c in range(width):
                t = tiles[r * width + c]
                ter, elev, flg, sid, pid, sov, ctrl, _, _, aidx, _ = t
                if ter == 1:
                    col_rgb = (54, 108, 134) if (flg & 0x04) else (24, 56, 86)
                else:
                    sh = 0.68 + 0.38 * (elev / 255.0)
                    if sov >= 0:
                        fc = COUNTRIES_1805[sov][4]
                        base = (fc[0] * 0.48 + 195 * 0.52, fc[1] * 0.48 + 185 * 0.52, fc[2] * 0.48 + 162 * 0.52)
                    else:
                        base = (182, 174, 152)
                    if flg & 0x02:
                        base = (78, 134, 166)
                    col_rgb = tuple(min(255, max(0, int(v * sh))) for v in base)
                for dy in range(2):
                    for dx in range(2):
                        px[min(pw - 1, c * 2 + dx + (1 if (r & 1) else 0)), min(ph - 1, r * 2 + dy)] = col_rgb
        d = ImageDraw.Draw(prev)
        for _, best_t, sov_id, hub in hub_resolved:
            hc, hr = best_t % width, best_t // width
            x = hc * 2 + (1 if (hr & 1) else 0)
            y = hr * 2
            rad = 3 if hub[9] else (2 if hub[10] else 1)
            fill = (255, 224, 128) if hub[9] else (245, 245, 245)
            d.ellipse((x - rad, y - rad, x + rad, y + rad), fill=fill, outline=(25, 20, 15))
        preview_path.parent.mkdir(parents=True, exist_ok=True)
        prev.save(preview_path)

    return {
        "world_file": world_name,
        "world_bytes": len(buf),
        "world_sha256": hashlib.sha256(buf).hexdigest(),
        "relief_file": relief_name,
        "relief_bytes": (out_dir / relief_name).stat().st_size,
        "width": width,
        "height": height,
        "countries": len(COUNTRIES_1805),
        "provinces": len(provinces),
        "hubs": len(hub_resolved),
        "corps": len(corps_defs),
        "land_tiles": int(sum(1 for t in tiles if t[0] != 1)),
    }


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--geodata", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--width", type=int, default=512)
    ap.add_argument("--height", type=int, default=256)
    ap.add_argument("--preview", type=Path, default=None)
    args = ap.parse_args()
    report = compile_world(args.geodata, args.out, args.width, args.height, args.preview)
    print(json.dumps(report, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
