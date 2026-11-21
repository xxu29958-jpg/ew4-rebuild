#!/usr/bin/env python3
"""Pack the V0.5 3x3 Napoleonic Regalia & Ordnance/Logistics sheets into assets_global/global_items.png."""

from __future__ import annotations

import argparse
from collections import deque
from pathlib import Path
from PIL import Image, ImageFilter


CELL_W = 128
CELL_H = 128
GRID_COLS = 6
GRID_ROWS = 3

# Maps V0.5 catalog slot 0..17 -> (sheet_index 1|2, row 0..2, col 0..2)
ITEM_LAYOUT = [
    # 0..5: Commander Regalia (RegaliaId 1..6)
    (1, 0, 0),  # 0: royal_flintlock
    (1, 0, 1),  # 1: damascus_sabre
    (1, 0, 2),  # 2: arabian_charger
    (1, 1, 0),  # 3: imperial_eagle
    (1, 1, 1),  # 4: brass_spyglass
    (1, 1, 2),  # 5: field_manual
    # 6..12: Unit Ordnance (OrdnanceId 1..7)
    (2, 0, 0),  # 6: gribeauval_carriage
    (2, 0, 1),  # 7: siege_mortar
    (2, 0, 2),  # 8: pontoon_wagon
    (1, 2, 2),  # 9: rifled_carbine
    (1, 2, 0),  # 10: heavy_cuirass
    (1, 2, 1),  # 11: copper_sheathing
    (2, 1, 0),  # 12: congreve_rocket
    # 13..17: Field Consumables (ConsumableId 1..5)
    (2, 1, 1),  # 13: hardtack_pack
    (2, 1, 2),  # 14: spare_ammunition
    (2, 2, 0),  # 15: sapper_petard
    (2, 2, 1),  # 16: field_ambulance
    (2, 2, 2),  # 17: abatis_timber (also tactical Abatis icon)
]


def extract_cell_alpha(cell: Image.Image) -> Image.Image:
    """Flood-fill dark studio backdrop from cell perimeter to preserve dark interior shading."""
    rgba = cell.convert("RGBA")
    w, h = rgba.size
    px = rgba.load()

    # Sample border corners of the sub-cell for exact dark studio chromatic reference.
    samples = [px[0, 0], px[w - 1, 0], px[0, h - 1], px[w - 1, h - 1]]
    bg_r = sum(c[0] for c in samples) // 4
    bg_g = sum(c[1] for c in samples) // 4
    bg_b = sum(c[2] for c in samples) // 4

    def is_bg(r: int, g: int, b: int) -> bool:
        dr = r - bg_r
        dg = g - bg_g
        db = b - bg_b
        dist2 = dr * dr + dg * dg + db * db
        luma = 0.299 * r + 0.587 * g + 0.114 * b
        return dist2 <= 26 * 26 and luma <= 42.0

    visited = bytearray(w * h)
    bg_mask = bytearray(w * h)
    q: deque[tuple[int, int]] = deque()
    for x in range(w):
        q.append((x, 0))
        q.append((x, h - 1))
    for y in range(1, h - 1):
        q.append((0, y))
        q.append((w - 1, y))

    while q:
        x, y = q.popleft()
        idx = y * w + x
        if visited[idx]:
            continue
        visited[idx] = 1
        r, g, b, _ = px[x, y]
        if not is_bg(r, g, b):
            continue
        bg_mask[idx] = 1
        if x > 0 and not visited[idx - 1]:
            q.append((x - 1, y))
        if x + 1 < w and not visited[idx + 1]:
            q.append((x + 1, y))
        if y > 0 and not visited[idx - w]:
            q.append((x, y - 1))
        if y + 1 < h and not visited[idx + w]:
            q.append((x, y + 1))

    # Also punch out enclosed cool-navy studio pockets (e.g. inside reins, rifle sling, anchor, rope loop)
    # while leaving warm wood/iron shadows intact.
    pocket_vis = bytearray(bg_mask)
    for sy in range(h):
        for sx in range(w):
            sidx = sy * w + sx
            if pocket_vis[sidx]:
                continue
            r, g, b, _ = px[sx, sy]
            if not (is_bg(r, g, b) and max(r, g, b) <= 28):
                continue
            comp: list[int] = []
            pq: deque[tuple[int, int]] = deque([(sx, sy)])
            pocket_vis[sidx] = 1
            while pq:
                cx, cy = pq.popleft()
                cidx = cy * w + cx
                comp.append(cidx)
                for nx, ny in ((cx - 1, cy), (cx + 1, cy), (cx, cy - 1), (cx, cy + 1)):
                    if 0 <= nx < w and 0 <= ny < h:
                        nidx = ny * w + nx
                        if pocket_vis[nidx]:
                            continue
                        nr, ng, nb, _ = px[nx, ny]
                        dist2_bg = (nr - bg_r) ** 2 + (ng - bg_g) ** 2 + (nb - bg_b) ** 2
                        if dist2_bg <= 14 * 14 and max(nr, ng, nb) <= 30:
                            pocket_vis[nidx] = 1
                            pq.append((nx, ny))
            if len(comp) >= 20:
                for cidx in comp:
                    bg_mask[cidx] = 1

    # Build clean foreground alpha mask with 1px soft halo trim against bg spill.
    alpha_img = Image.new("L", (w, h), 255)
    apx = alpha_img.load()
    for y in range(h):
        row_off = y * w
        for x in range(w):
            if bg_mask[row_off + x]:
                apx[x, y] = 0
                px[x, y] = (0, 0, 0, 0)
            else:
                # Feather edge pixels touching background that still carry partial bg tint.
                touch_bg = (
                    (x > 0 and bg_mask[row_off + x - 1])
                    or (x + 1 < w and bg_mask[row_off + x + 1])
                    or (y > 0 and bg_mask[row_off + x - w])
                    or (y + 1 < h and bg_mask[row_off + x + w])
                )
                if touch_bg:
                    r, g, b, _ = px[x, y]
                    dist = ((r - bg_r) ** 2 + (g - bg_g) ** 2 + (b - bg_b) ** 2) ** 0.5
                    if dist < 44.0:
                        soft = max(0, min(255, int((dist - 16.0) / 28.0 * 255)))
                        apx[x, y] = soft

    # Crop tight bounding box and rescale centered into CELL_W x CELL_H with padding.
    alpha_smooth = alpha_img.filter(ImageFilter.GaussianBlur(radius=0.35))
    rgba.putalpha(alpha_smooth)
    bbox = rgba.getbbox()
    if bbox is None:
        return Image.new("RGBA", (CELL_W, CELL_H), (0, 0, 0, 0))
    cropped = rgba.crop(bbox)
    cw, ch = cropped.size
    target = int(min(CELL_W, CELL_H) * 0.84)
    scale = min(target / max(1, cw), target / max(1, ch))
    nw = max(1, int(round(cw * scale)))
    nh = max(1, int(round(ch * scale)))
    resized = cropped.resize((nw, nh), Image.Resampling.LANCZOS)

    out = Image.new("RGBA", (CELL_W, CELL_H), (0, 0, 0, 0))
    ox = (CELL_W - nw) // 2
    oy = (CELL_H - nh) // 2
    out.paste(resized, (ox, oy), resized)
    return out


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--sheet1", required=True, type=Path)
    parser.add_argument("--sheet2", required=True, type=Path)
    parser.add_argument(
        "--output",
        type=Path,
        default=Path("assets_global/global_items.png"),
    )
    args = parser.parse_args()

    s1 = Image.open(args.sheet1)
    s2 = Image.open(args.sheet2)
    sheets = {1: s1, 2: s2}

    atlas = Image.new("RGBA", (GRID_COLS * CELL_W, GRID_ROWS * CELL_H), (0, 0, 0, 0))
    for idx, (sheet_id, row, col) in enumerate(ITEM_LAYOUT):
        img = sheets[sheet_id]
        sw, sh = img.size
        x0 = (sw * col) // 3
        y0 = (sh * row) // 3
        x1 = (sw * (col + 1)) // 3
        y1 = (sh * (row + 1)) // 3
        cell = img.crop((x0, y0, x1, y1))
        sprite = extract_cell_alpha(cell)
        dest_col = idx % GRID_COLS
        dest_row = idx // GRID_COLS
        atlas.paste(sprite, (dest_col * CELL_W, dest_row * CELL_H), sprite)

    args.output.parent.mkdir(parents=True, exist_ok=True)
    atlas.save(args.output, optimize=True)
    print(f"Packed {len(ITEM_LAYOUT)} V0.5 item icons -> {args.output} ({atlas.size[0]}x{atlas.size[1]})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
