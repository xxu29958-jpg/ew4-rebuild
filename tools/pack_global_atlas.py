#!/usr/bin/env python3
"""Pack clean alpha-extracted 2.5D Napoleonic miniature/landmark sprites & paper grain into assets_global/."""

from __future__ import annotations

import argparse
from collections import deque
from pathlib import Path
from PIL import Image


def extract_quadrant_floodfill(cell: Image.Image) -> Image.Image:
    """Remove contiguous exterior near-black background via corner BFS while preserving interior dark details."""
    rgb = cell.convert("RGB")
    w, h = rgb.size
    px = rgb.load()

    def is_bg(r: int, g: int, b: int) -> bool:
        return r < 18 and g < 18 and b < 18

    visited = bytearray(w * h)
    q: deque[tuple[int, int]] = deque()
    for x in range(w):
        for y in (0, h - 1):
            r, g, b = px[x, y]
            if is_bg(r, g, b):
                idx = y * w + x
                if not visited[idx]:
                    visited[idx] = 1
                    q.append((x, y))
    for y in range(h):
        for x in (0, w - 1):
            r, g, b = px[x, y]
            if is_bg(r, g, b):
                idx = y * w + x
                if not visited[idx]:
                    visited[idx] = 1
                    q.append((x, y))

    while q:
        x, y = q.popleft()
        for nx, ny in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
            if 0 <= nx < w and 0 <= ny < h:
                idx = ny * w + nx
                if not visited[idx]:
                    r, g, b = px[nx, ny]
                    if is_bg(r, g, b):
                        visited[idx] = 1
                        q.append((nx, ny))

    # Also remove enclosed pure-black void pockets (e.g. between ship sails & masts) >= 48 px
    seen_inner = bytearray(w * h)
    for sy in range(h):
        for sx in range(w):
            sidx = sy * w + sx
            if visited[sidx] or seen_inner[sidx]:
                continue
            r, g, b = px[sx, sy]
            if r <= 12 and g <= 12 and b <= 12:
                comp = [sidx]
                seen_inner[sidx] = 1
                head = 0
                while head < len(comp):
                    cur = comp[head]
                    head += 1
                    cx, cy = cur % w, cur // w
                    for nx, ny in ((cx + 1, cy), (cx - 1, cy), (cx, cy + 1), (cx, cy - 1)):
                        if 0 <= nx < w and 0 <= ny < h:
                            nidx = ny * w + nx
                            if not visited[nidx] and not seen_inner[nidx]:
                                nr, ng, nb = px[nx, ny]
                                if nr <= 12 and ng <= 12 and nb <= 12:
                                    seen_inner[nidx] = 1
                                    comp.append(nidx)
                if len(comp) >= 48:
                    for idx in comp:
                        visited[idx] = 1

    # Build alpha channel and 1-px soft edge feather against dark JPEG compression fringe
    alpha = bytearray(w * h)
    for y in range(h):
        row = y * w
        for x in range(w):
            if visited[row + x]:
                alpha[row + x] = 0
            else:
                r, g, b = px[x, y]
                lum = (r + g + b) // 3
                bg_nbs = 0
                for nx, ny in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                    if 0 <= nx < w and 0 <= ny < h and visited[ny * w + nx]:
                        bg_nbs += 1
                if bg_nbs > 0 and lum < 36:
                    alpha[row + x] = max(0, min(255, int(lum * 5)))
                elif bg_nbs > 0:
                    alpha[row + x] = 200
                else:
                    alpha[row + x] = 255

    rgba = Image.new("RGBA", (w, h))
    out_px = rgba.load()
    for y in range(h):
        row = y * w
        for x in range(w):
            a = alpha[row + x]
            if a == 0:
                out_px[x, y] = (0, 0, 0, 0)
            else:
                r, g, b = px[x, y]
                out_px[x, y] = (r, g, b, a)
    return rgba


def fit_cell(rgba: Image.Image, cell_size: int = 512, pad: int = 16) -> Image.Image:
    bbox = rgba.getbbox()
    if bbox:
        rgba = rgba.crop(bbox)
    max_dim = cell_size - pad * 2
    scale = min(max_dim / max(1, rgba.width), max_dim / max(1, rgba.height))
    nw = max(1, int(round(rgba.width * scale)))
    nh = max(1, int(round(rgba.height * scale)))
    resized = rgba.resize((nw, nh), Image.Resampling.LANCZOS)
    canvas = Image.new("RGBA", (cell_size, cell_size), (0, 0, 0, 0))
    # Anchor bottom-center cleanly with slight margin so all miniatures ground symmetrically!
    ox = (cell_size - nw) // 2
    oy = cell_size - pad - nh
    canvas.paste(resized, (ox, oy))
    return canvas


def build_atlas(landmarks_src: Path, corps_src: Path, paper_src: Path, out_dir: Path, preview_path: Path | None) -> None:
    out_dir.mkdir(parents=True, exist_ok=True)
    cell = 512
    atlas = Image.new("RGBA", (cell * 4, cell * 2), (0, 0, 0, 0))

    def split_quads(img: Image.Image) -> list[Image.Image]:
        w, h = img.size
        hw, hh = w // 2, h // 2
        return [
            img.crop((0, 0, hw, hh)),
            img.crop((hw, 0, w, hh)),
            img.crop((0, hh, hw, h)),
            img.crop((hw, hh, w, h)),
        ]

    lm_img = Image.open(landmarks_src)
    cr_img = Image.open(corps_src)
    # Row 0 slots 0..3: Capital, Town, Star Fort, Port
    for idx, q in enumerate(split_quads(lm_img)):
        cleaned = fit_cell(extract_quadrant_floodfill(q), cell)
        atlas.paste(cleaned, (idx * cell, 0))
    # Row 1 slots 4..7: Infantry, Cavalry, Artillery, Flagship
    for idx, q in enumerate(split_quads(cr_img)):
        cleaned = fit_cell(extract_quadrant_floodfill(q), cell)
        atlas.paste(cleaned, (idx * cell, cell))

    # Downsample to crisp 1024x512 RGBA PNG (~450KB, crisp 256x256 per miniature!)
    atlas_out = atlas.resize((1024, 512), Image.Resampling.LANCZOS)
    atlas_out.save(out_dir / "global_sprites.png", optimize=True)

    # Seamless grayscale paper micro-grain tile (512x512 RGB)
    paper = Image.open(paper_src).convert("L").resize((512, 512), Image.Resampling.LANCZOS)
    paper_rgb = Image.merge("RGB", (paper, paper, paper))
    paper_rgb.save(out_dir / "global_paper.png", optimize=True)

    if preview_path is not None:
        # Composite onto parchment checkerboard to inspect zero holes and zero halos
        chk = Image.new("RGB", atlas_out.size, (52, 74, 88))
        cpx = chk.load()
        for y in range(atlas_out.height):
            for x in range(atlas_out.width):
                if ((x // 16) + (y // 16)) & 1:
                    cpx[x, y] = (68, 92, 108)
        chk.paste(atlas_out, (0, 0), atlas_out)
        chk.save(preview_path)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--landmarks", type=Path, required=True)
    ap.add_argument("--corps", type=Path, required=True)
    ap.add_argument("--paper", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--preview", type=Path, default=None)
    args = ap.parse_args()
    build_atlas(args.landmarks, args.corps, args.paper, args.out, args.preview)


if __name__ == "__main__":
    main()
