"""Generate painterly copperplate & gouache V2.5 atlases (Imhof NW 315° lighting).

Pure Pillow + stdlib implementation (zero numpy/scipy dependency, sub-second build).
Outputs 512x512 RGBA sheets super-sampled at 1024x1024 (256x256 per cell -> Lanczos 128x128):
  - v25-decals.png
  - v25-trenches.png
  - v25-settlement-tiers.png
Uses fixed RNG seed 1805 for byte-reproducible builds.
"""
from __future__ import annotations

import math
from pathlib import Path
import random
from PIL import Image, ImageChops, ImageDraw, ImageFilter


CANVAS_SIZE = 1024
CELL = 256  # 4x4 grid on 1024x1024, downsampled 2x to 512x512 RGBA (128x128 cells)


def _fbm_l(rng: random.Random, sigmas: tuple[float, ...] = (14.0, 5.5, 2.0),
           weights: tuple[float, ...] = (0.55, 0.30, 0.15)) -> Image.Image:
    """Create organic greyscale fBm noise image in L mode (0..255, centered ~128)."""
    acc = [0.0] * (CELL * CELL)
    for sigma, w in zip(sigmas, weights):
        raw = bytes(rng.getrandbits(8) for _ in range(CELL * CELL))
        layer = Image.frombytes("L", (CELL, CELL), raw).filter(ImageFilter.GaussianBlur(sigma))
        data = layer.tobytes()
        amp = w * max(1.5, sigma * 0.52)
        for i in range(CELL * CELL):
            acc[i] += (data[i] - 128) * amp
    out = bytearray(CELL * CELL)
    for i, v in enumerate(acc):
        val = int(128.0 + v)
        out[i] = 0 if val < 0 else (255 if val > 255 else val)
    return Image.frombytes("L", (CELL, CELL), bytes(out))


def _relief_shade(height_l: Image.Image, base_rgb: Image.Image,
                  sun_rgb: tuple[int, int, int] = (242, 224, 178),
                  cool_rgb: tuple[int, int, int] = (44, 40, 46),
                  strength: float = 0.45) -> Image.Image:
    """Apply true NW 315° oblique warm sunlight & SE cool ambient relief shading.

    In PIL, offset(dx, dy) reads old(x - dx, y - dy). Thus:
      nw = offset(-2, -2) = h(x+2, y+2) (further SE along dome slope),
      se = offset(+2, +2) = h(x-2, y-2) (further NW).
    Wait: facing the NW (-1,-1) sun means h increases going SE -> (nw - se) > 0!
    """
    nw = ImageChops.offset(height_l, -2, -2)
    se = ImageChops.offset(height_l, 2, 2)
    lit_slope = ImageChops.subtract(nw, se, scale=0.45, offset=0).point(
        lambda p: min(240, int(p * 3.0 * strength)))
    shd_slope = ImageChops.subtract(se, nw, scale=0.45, offset=0).point(
        lambda p: min(230, int(p * 2.8 * strength)))

    out = base_rgb.convert("RGB")
    out = Image.composite(Image.new("RGB", (CELL, CELL), sun_rgb), out, lit_slope)
    out = Image.composite(Image.new("RGB", (CELL, CELL), cool_rgb), out, shd_slope)
    return out


def _organic_mask(rx: float, ry: float, cx: float, cy: float,
                  noise_l: Image.Image, noise_amp: float = 0.18,
                  soft_blur: float = 4.0) -> Image.Image:
    """Create eroded organic alpha mask from ellipse + fBm perturbation."""
    base = Image.new("L", (CELL, CELL), 0)
    ImageDraw.Draw(base).ellipse((cx - rx, cy - ry, cx + rx, cy + ry), fill=255)
    base = base.filter(ImageFilter.GaussianBlur(max(2.0, min(rx, ry) * 0.28)))
    b_bytes = base.tobytes()
    n_bytes = noise_l.tobytes()
    out = bytearray(CELL * CELL)
    amp = noise_amp * 255.0
    for i in range(CELL * CELL):
        v = b_bytes[i] + ((n_bytes[i] - 128) / 128.0) * amp * (0.35 + b_bytes[i] / 255.0)
        v = (v - 112.0) * 2.15 + 128.0
        out[i] = 0 if v < 0 else (255 if v > 255 else int(v))
    img = Image.frombytes("L", (CELL, CELL), bytes(out))
    if soft_blur > 0.5:
        img = img.filter(ImageFilter.GaussianBlur(soft_blur))
    return img


def _textured_fill(rgb: tuple[int, int, int], noise_l: Image.Image,
                   grain_amp: float = 0.24) -> Image.Image:
    """Solid pigment modulated subtly by painterly paper/soil grain."""
    n_bytes = noise_l.tobytes()
    r0, g0, b0 = rgb
    out = bytearray(CELL * CELL * 3)
    k = 0
    for n in n_bytes:
        dv = (n - 128) * grain_amp
        r = int(r0 + dv)
        g = int(g0 + dv * 0.9)
        b = int(b0 + dv * 0.75)
        out[k] = 0 if r < 0 else (255 if r > 255 else r)
        out[k + 1] = 0 if g < 0 else (255 if g > 255 else g)
        out[k + 2] = 0 if b < 0 else (255 if b > 255 else b)
        k += 3
    return Image.frombytes("RGB", (CELL, CELL), bytes(out))


def _new_cell() -> Image.Image:
    return Image.new("RGBA", (CELL, CELL), (0, 0, 0, 0))


def _paste_cell(sheet: Image.Image, cell_idx: int, cell_img: Image.Image) -> None:
    col = cell_idx % 4
    row = cell_idx // 4
    sheet.alpha_composite(cell_img, (col * CELL, row * CELL))


def _draw_sandbag_pillow(rng: random.Random, cx: float, cy: float,
                         w: float, h: float, angle: float,
                         tint_shift: int = 0, burnt: bool = False) -> Image.Image:
    """Draw one rounded burlap sandbag with volumetric NW highlight & sepia stitch crease."""
    bw, bh = int(w * 2), int(h * 2)
    bx0, by0 = int(cx - bw // 2), int(cy - bh // 2)
    bag_h = Image.new("L", (CELL, CELL), 0)
    tmp = Image.new("L", (bw, bh), 0)
    td = ImageDraw.Draw(tmp)
    pad = 8
    td.rounded_rectangle((pad, pad, bw - pad, bh - pad), radius=int(h * 0.44), fill=205)
    td.rounded_rectangle((pad + 4, pad + 3, bw - pad - 4, bh - pad - 5), radius=int(h * 0.34), fill=255)
    rot_h = tmp.filter(ImageFilter.GaussianBlur(3.2)).rotate(-angle, resample=Image.Resampling.BICUBIC)
    bag_h.paste(rot_h, (bx0, by0))

    n = _fbm_l(rng, (3.0, 1.2), (0.6, 0.4))
    col = (118, 102, 78) if burnt else (178 + tint_shift, 155 + tint_shift, 114 + tint_shift // 2)
    base_rgb = _textured_fill(col, n, 0.24)
    lit_rgb = _relief_shade(bag_h, base_rgb, (242, 224, 180), (46, 36, 26), strength=0.68)

    alpha = bag_h.point(lambda p: 0 if p < 28 else min(255, (p - 28) * 3))
    outline_h = bag_h.filter(ImageFilter.FIND_EDGES).point(lambda p: min(175, int(p * 1.4)))
    lit_rgb = Image.composite(Image.new("RGB", (CELL, CELL), (62, 48, 34)), lit_rgb, outline_h)
    return Image.merge("RGBA", (*lit_rgb.split(), alpha))


def build_trenches_sheet(rng: random.Random) -> Image.Image:
    sheet = Image.new("RGBA", (CANVAS_SIZE, CANVAS_SIZE), (0, 0, 0, 0))

    # 0, 10, 11: Earthen fighting pits / trench hubs (intact, damaged, ruined)
    for idx, mode in ((0, "intact"), (10, "damaged"), (11, "ruined")):
        n1 = _fbm_l(rng, (14.0, 5.0, 2.0), (0.55, 0.30, 0.15))
        n2 = _fbm_l(rng, (6.0, 2.5), (0.6, 0.4))
        outer = _organic_mask(58, 44, 128, 134, n1, 0.22, 5.5)
        pit = _organic_mask(33 if mode != "ruined" else 37, 23 if mode != "ruined" else 26,
                            128, 136, n2, 0.18, 3.0)
        berm_h = ImageChops.subtract(outer, pit)
        h_field = ImageChops.add(berm_h.point(lambda p: 90 + p // 2),
                                 Image.new("L", (CELL, CELL), 80))
        h_field = ImageChops.subtract(h_field, pit.point(lambda p: int(p * 0.45)))
        parapet_rgb = _textured_fill(
            (154, 132, 94) if mode == "intact" else (130, 110, 80) if mode == "damaged" else (104, 88, 66), n1, 0.25)
        floor_rgb = _textured_fill(
            (66, 52, 36) if mode == "intact" else (52, 41, 30) if mode == "damaged" else (42, 33, 24), n2, 0.20)
        base = Image.composite(floor_rgb, parapet_rgb, pit)
        lit = _relief_shade(h_field, base, (232, 208, 158), (38, 30, 22), strength=0.64)
        alpha = ImageChops.lighter(outer.point(lambda p: int(p * 0.94)), pit)
        cell = Image.merge("RGBA", (*lit.split(), alpha))
        d = ImageDraw.Draw(cell)
        if mode == "intact":
            for px in range(100, 156, 8):
                d.line([(px, 128), (px + 2, 144)], fill=(74, 54, 34, 225), width=4)
            d.rounded_rectangle((96, 127, 160, 133), radius=2, fill=(148, 120, 82, 238), outline=(58, 42, 26, 225))
            d.rounded_rectangle((96, 137, 160, 143), radius=2, fill=(134, 108, 72, 238), outline=(54, 40, 26, 225))
        elif mode == "damaged":
            d.line([(104, 132), (144, 126)], fill=(120, 96, 66, 220), width=5)
            d.line([(114, 142), (140, 137)], fill=(72, 54, 34, 210), width=4)
        else:
            d.line([(108, 130), (136, 144)], fill=(45, 34, 24, 220), width=5)
            d.line([(140, 126), (124, 142)], fill=(54, 42, 30, 205), width=4)
        _paste_cell(sheet, idx, cell)

    # 1, 2, 3: Volumetric sandbag parapets
    for idx, mode in ((1, "intact"), (2, "damaged"), (3, "ruined")):
        n = _fbm_l(rng, (12.0, 4.5), (0.6, 0.4))
        apron_m = _organic_mask(94, 32, 130, 146, n, 0.18, 6.0).point(
            lambda p: int(p * (0.50 if mode != "ruined" else 0.62)))
        cell = Image.merge("RGBA", (*_textured_fill((84, 70, 50), n, 0.20).split(), apron_m))
        d = ImageDraw.Draw(cell)
        if mode == "intact":
            for sx in (68, 128, 188):
                d.line([(sx, 96), (sx, 148)], fill=(66, 48, 28, 255), width=7)
                d.line([(sx - 1, 96), (sx - 1, 146)], fill=(134, 104, 64, 255), width=2)
            bags = [
                (64, 136, 44, 22, -4, -6), (106, 138, 44, 22, 2, 4), (148, 138, 44, 22, -2, -3), (190, 135, 42, 22, 5, 6),
                (82, 120, 44, 20, -2, 8), (126, 122, 46, 20, 1, -4), (170, 120, 44, 20, 3, 5),
                (104, 106, 42, 18, -1, 6), (148, 106, 42, 18, 2, -5),
            ]
            for bag_args in bags:
                cell.alpha_composite(_draw_sandbag_pillow(rng, *bag_args))
        elif mode == "damaged":
            d.line([(72, 106), (80, 148)], fill=(68, 48, 28, 240), width=6)
            d.line([(178, 104), (172, 147)], fill=(62, 44, 26, 240), width=6)
            for idx_b, bag_args in enumerate([
                (68, 138, 42, 21, -9, -4), (114, 144, 38, 18, 18, 0), (174, 136, 44, 21, -6, 6),
                (86, 122, 40, 19, -5, 4), (168, 121, 36, 18, 14, -5),
            ]):
                cell.alpha_composite(_draw_sandbag_pillow(rng, *bag_args, burnt=(idx_b == 1)))
        else:
            crater_m = _organic_mask(44, 24, 128, 138, n, 0.24, 4.0)
            cell.alpha_composite(Image.merge("RGBA", (*_textured_fill((52, 41, 30), n, 0.22).split(),
                                                      crater_m.point(lambda p: int(p * 0.85)))))
            for bag_args in ((78, 141, 34, 16, -24, 0), (172, 143, 34, 16, 27, 4)):
                cell.alpha_composite(_draw_sandbag_pillow(rng, *bag_args, burnt=True))
        _paste_cell(sheet, idx, cell)

    # 4, 5, 6: Chevaux-de-frise anti-cavalry wooden stakes
    for idx, mode in ((4, "intact"), (5, "damaged"), (6, "ruined")):
        n = _fbm_l(rng, (10.0, 4.0), (0.6, 0.4))
        sh_m = _organic_mask(90, 22, 132, 148, n, 0.14, 7.0).point(lambda p: int(p * 0.42))
        cell = Image.merge("RGBA", (*_textured_fill((46, 36, 25), n, 0.12).split(), sh_m))
        d = ImageDraw.Draw(cell)
        if mode == "intact":
            for sx in (68, 108, 148, 188):
                d.line([(sx + 16, 150), (sx - 12, 98)], fill=(78, 57, 36, 255), width=7)
                d.line([(sx + 15, 148), (sx - 13, 98)], fill=(120, 92, 58, 255), width=2)
                d.line([(sx - 16, 150), (sx + 12, 98)], fill=(138, 108, 68, 255), width=7)
                d.line([(sx - 17, 148), (sx + 11, 98)], fill=(192, 160, 112, 255), width=2)
                d.polygon([(sx - 14, 94), (sx - 9, 102), (sx - 17, 104)], fill=(140, 146, 150, 245))
                d.polygon([(sx + 14, 94), (sx + 18, 104), (sx + 10, 102)], fill=(176, 180, 182, 245))
            d.line([(48, 131), (208, 129)], fill=(86, 63, 39, 255), width=11)
            d.line([(48, 128), (208, 126)], fill=(166, 134, 88, 255), width=4)
            for sx in (68, 108, 148, 188):
                d.ellipse((sx - 5, 124, sx + 5, 136), fill=(198, 174, 124, 245), outline=(74, 54, 34, 255), width=2)
        elif mode == "damaged":
            for sx in (72, 174):
                d.line([(sx + 14, 150), (sx - 10, 104)], fill=(76, 56, 35, 245), width=6)
                d.line([(sx - 14, 150), (sx + 10, 104)], fill=(132, 102, 64, 245), width=6)
            d.line([(54, 134), (118, 126)], fill=(96, 72, 46, 245), width=9)
            d.line([(146, 130), (198, 140)], fill=(88, 66, 42, 245), width=9)
        else:
            d.line([(66, 144), (116, 130)], fill=(68, 51, 34, 235), width=7)
            d.line([(134, 146), (182, 126)], fill=(58, 43, 28, 235), width=7)
            d.line([(92, 124), (114, 152)], fill=(84, 64, 42, 225), width=6)
        _paste_cell(sheet, idx, cell)

    # 7, 8, 9: Gabion Artillery Redoubt
    for idx, mode in ((7, "intact"), (8, "damaged"), (9, "ruined")):
        n1 = _fbm_l(rng, (14.0, 5.0, 2.0), (0.55, 0.30, 0.15))
        n2 = _fbm_l(rng, (6.0, 2.0), (0.6, 0.4))
        apron = _organic_mask(102 if mode != "ruined" else 88, 58 if mode != "ruined" else 48,
                              128, 138, n1, 0.20, 6.0)
        inner = _organic_mask(64, 36, 128, 146, n2, 0.14, 3.5)
        cut = Image.new("L", (CELL, CELL), 255)
        ImageDraw.Draw(cut).rectangle((84, 148, 172, 220), fill=95)
        cut = cut.filter(ImageFilter.GaussianBlur(10.0))
        berm_h = ImageChops.multiply(ImageChops.subtract(apron, inner), cut)
        earth_col = _textured_fill((146, 124, 90) if mode != "ruined" else (92, 76, 56), n1, 0.26)
        pit_col = _textured_fill((76, 62, 44) if mode != "ruined" else (48, 38, 28), n2, 0.20)
        base = Image.composite(pit_col, earth_col, inner)
        h_field = ImageChops.subtract(ImageChops.add(berm_h.point(lambda p: 110 + p // 2),
                                                     Image.new("L", (CELL, CELL), 40)),
                                      inner.point(lambda p: int(p * 0.25)))
        lit = _relief_shade(h_field, base, (236, 212, 162), (38, 30, 22), strength=0.66)
        alpha = ImageChops.lighter(apron.point(lambda p: int(p * 0.88)), inner.point(lambda p: int(p * 0.72)))
        alpha = ImageChops.multiply(alpha, cut.point(lambda p: min(255, int(p * 1.45))))
        cell = Image.merge("RGBA", (*lit.split(), alpha))
        d = ImageDraw.Draw(cell)

        if mode != "ruined":
            for py_idx in range(5):
                py = 128 + py_idx * 9
                pw = 40 if mode == "intact" else (32 if py_idx != 2 else 18)
                d.rounded_rectangle((128 - pw, py, 128 + pw, py + 7), radius=2,
                                    fill=(136 - py_idx * 4, 108 - py_idx * 4, 72 - py_idx * 3, 235),
                                    outline=(62, 46, 30, 220))
                d.line([(128 - pw + 2, py + 2), (128 + pw - 2, py + 2)], fill=(176, 146, 102, 180), width=1)

        gabions = [(62, 122), (82, 100), (110, 88), (146, 88), (174, 100), (194, 122)]
        if mode == "damaged":
            gabions = [(62, 122), (82, 100), (174, 100), (194, 122)]
        elif mode == "ruined":
            gabions = [(70, 126), (184, 126)]
        for g_i, (gx_p, gy_p) in enumerate(gabions):
            tint_g = (g_i % 3 - 1) * 8
            d.rounded_rectangle((gx_p - 11, gy_p - 12, gx_p + 11, gy_p + 15), radius=5,
                                fill=(154 + tint_g, 130 + tint_g, 90, 255), outline=(66, 50, 32, 255), width=2)
            d.rectangle((gx_p - 9, gy_p - 8, gx_p - 1, gy_p + 13), fill=(186 + tint_g, 160 + tint_g, 116, 240))
            d.rectangle((gx_p + 2, gy_p - 8, gx_p + 9, gy_p + 13), fill=(112 + tint_g, 90, 58, 240))
            for wy_band in range(gy_p - 6, gy_p + 13, 5):
                d.line([(gx_p - 10, wy_band), (gx_p + 10, wy_band)], fill=(78, 58, 36, 210), width=1)
            d.ellipse((gx_p - 11, gy_p - 16, gx_p + 11, gy_p - 7), fill=(86, 68, 46, 255),
                      outline=(58, 44, 28, 255), width=2)
        if mode == "damaged":
            breach_m = _organic_mask(26, 16, 128, 92, n2, 0.24, 3.0)
            cell.alpha_composite(Image.merge("RGBA", (*_textured_fill((46, 36, 26), n2, 0.16).split(),
                                                      breach_m.point(lambda p: int(p * 0.85)))))
        _paste_cell(sheet, idx, cell)

    # 12: berm_brush, 13: fascine, 14: reinforced sapper corner traverse + ammo crate, 15: mud stamp
    for idx, kind in ((12, "berm"), (13, "fascine"), (14, "traverse"), (15, "mud")):
        n = _fbm_l(rng, (12.0, 4.0), (0.6, 0.4))
        if kind in ("berm", "mud"):
            m = _organic_mask(74, 52, 128, 128, n, 0.24, 7.0)
            col = (146, 126, 92) if kind == "berm" else (60, 46, 32)
            rgb = _relief_shade(m, _textured_fill(col, n, 0.24), (228, 206, 160), (36, 28, 20), 0.58)
            cell = Image.merge("RGBA", (*rgb.split(), m.point(lambda p: int(p * 0.72))))
        elif kind == "fascine":
            cell = _new_cell()
            d = ImageDraw.Draw(cell)
            for sy in range(114, 142, 6):
                d.line([(80, sy), (176, sy)], fill=(122, 96, 62, 235), width=4)
                d.line([(80, sy - 1), (176, sy - 1)], fill=(168, 138, 94, 200), width=1)
            for bx in (96, 128, 160):
                d.line([(bx, 110), (bx, 146)], fill=(64, 48, 30, 240), width=4)
        else:
            # 14: Traverse revetment + timber ammo locker + coiled gabion fascine
            n14 = _fbm_l(rng, (8.0, 3.0), (0.6, 0.4))
            m14 = _organic_mask(52, 34, 128, 132, n14, 0.20, 4.0)
            rgb14 = _relief_shade(m14, _textured_fill((128, 108, 76), n14, 0.20))
            cell = Image.merge("RGBA", (*rgb14.split(), m14.point(lambda p: int(p * 0.85))))
            d = ImageDraw.Draw(cell)
            d.rounded_rectangle((108, 112, 144, 136), radius=3, fill=(134, 106, 68, 250), outline=(58, 42, 28, 240), width=2)
            d.line([(110, 115), (142, 115)], fill=(184, 152, 106, 220), width=2)
            d.line([(104, 138), (152, 138)], fill=(96, 74, 48, 230), width=6)
        _paste_cell(sheet, idx, cell)

    return sheet.resize((512, 512), Image.Resampling.LANCZOS)


def build_decals_sheet(rng: random.Random) -> Image.Image:
    sheet = Image.new("RGBA", (CANVAS_SIZE, CANVAS_SIZE), (0, 0, 0, 0))

    # 0: contact_shadow_soft
    n0 = _fbm_l(rng, (10.0, 3.0), (0.6, 0.4))
    m0 = Image.new("L", (CELL, CELL), 0)
    ImageDraw.Draw(m0).ellipse((32, 82, 224, 182), fill=198)
    m0 = m0.filter(ImageFilter.GaussianBlur(22.0))
    _paste_cell(sheet, 0, Image.merge("RGBA", (*_textured_fill((38, 31, 22), n0, 0.08).split(), m0)))

    # 1: foundation_darkening
    n1 = _fbm_l(rng, (16.0, 5.0), (0.65, 0.35))
    m1 = _organic_mask(106, 62, 128, 140, n1, 0.14, 18.0).point(lambda p: int(p * 0.68))
    _paste_cell(sheet, 1, Image.merge("RGBA", (*_textured_fill((56, 46, 33), n1, 0.14).split(), m1)))

    # 2: crater_single (radial star blast + NW inner shadow + SE sunlit lip)
    nc = _fbm_l(rng, (10.0, 3.5), (0.55, 0.45))
    outer_c = _organic_mask(78, 50, 128, 134, nc, 0.25, 5.0)
    inner_c = _organic_mask(44, 28, 128, 135, nc, 0.20, 3.0)
    lip_h = ImageChops.subtract(outer_c, inner_c)
    crater_h = ImageChops.subtract(lip_h.point(lambda p: 130 + p // 2), inner_c.point(lambda p: int(p * 0.48)))
    lip_col = _textured_fill((132, 112, 82), nc, 0.26)
    pit_col = _textured_fill((46, 36, 26), nc, 0.20)
    c_rgb = _relief_shade(crater_h, Image.composite(pit_col, lip_col, inner_c),
                          (234, 210, 162), (34, 26, 18), strength=0.72)
    c2 = Image.merge("RGBA", (*c_rgb.split(), outer_c.point(lambda p: int(p * 0.90))))
    d2 = ImageDraw.Draw(c2)
    for k in range(14):
        ang = k * (math.pi * 2.0 / 14.0) + (k % 3) * 0.12
        dist = 54 + (k % 4) * 10
        ex = int(128 + math.cos(ang) * dist)
        ey = int(134 + math.sin(ang) * dist * 0.65)
        d2.ellipse((ex - 3, ey - 2, ex + 3, ey + 2), fill=(68, 54, 38, 165))
    _paste_cell(sheet, 2, c2)

    # 3: scorched_earth (ash soot splatters & radial blast trails)
    ns = _fbm_l(rng, (18.0, 5.5, 2.0), (0.55, 0.30, 0.15))
    ms = _organic_mask(92, 56, 128, 136, ns, 0.34, 10.0)
    rays = Image.new("L", (CELL, CELL), 0)
    dr = ImageDraw.Draw(rays)
    for k in range(12):
        ang = k * (math.pi * 2.0 / 12.0) + 0.2
        ln = 64 + (k % 3) * 18
        dr.line([(128, 136), (int(128 + math.cos(ang) * ln), int(136 + math.sin(ang) * ln * 0.68))],
                fill=165, width=10 - (k % 3) * 2)
    rays = rays.filter(ImageFilter.GaussianBlur(6.0))
    ms = ImageChops.lighter(ms.point(lambda p: int(p * 0.72)), rays.point(lambda p: int(p * 0.58)))
    _paste_cell(sheet, 3, Image.merge("RGBA", (*_textured_fill((36, 28, 22), ns, 0.24).split(), ms)))

    # 4: masonry_crack_light (natural organic wall fractures & scattered loose stone chips around plinth)
    c4 = _new_cell()
    d4 = ImageDraw.Draw(c4)
    for pts, w_line in (
        ([(86, 144), (92, 156), (89, 165), (96, 178)], 3),
        ([(164, 148), (159, 160), (163, 170), (156, 182)], 3),
        ([(118, 164), (122, 175), (119, 185)], 2),
    ):
        d4.line(pts, fill=(46, 36, 26, 195), width=w_line)
        d4.line([(px + 2, py) for px, py in pts], fill=(214, 200, 174, 110), width=1)
    # Scattered varied limestone fragments & roof tile shards (organic, non-periodic sizes)
    shards = [(76, 182, 8, 5, (148, 134, 112)), (92, 192, 6, 4, (132, 118, 96)),
              (108, 196, 10, 5, (158, 110, 84)), (134, 198, 7, 4, (138, 126, 104)),
              (150, 189, 9, 5, (152, 138, 116)), (170, 194, 6, 4, (124, 112, 92)),
              (116, 184, 5, 4, (164, 150, 128)), (164, 180, 7, 4, (154, 104, 80))]
    for sx, sy, sw, sh, scol in shards:
        d4.polygon([(sx, sy), (sx + sw, sy - 2), (sx + sw + 2, sy + sh), (sx + 1, sy + sh + 1)],
                   fill=(*scol, 225), outline=(56, 44, 32, 190))
    _paste_cell(sheet, 4, c4)

    # 5: masonry_crack_heavy (collapsed lower wall embrasure, irregular ashlar scree & soot stain)
    n5 = _fbm_l(rng, (12.0, 4.0), (0.6, 0.4))
    m5 = _organic_mask(84, 38, 128, 178, n5, 0.26, 10.0).point(lambda p: int(p * 0.74))
    c5 = Image.merge("RGBA", (*_textured_fill((38, 30, 24), n5, 0.18).split(), m5))
    d5 = ImageDraw.Draw(c5)
    d5.polygon([(112, 148), (136, 143), (144, 176), (106, 179)], fill=(36, 26, 20, 225), outline=(66, 52, 38, 220))
    d5.line([(88, 136), (96, 156), (90, 176), (99, 192)], fill=(34, 25, 19, 225), width=4)
    d5.line([(164, 138), (156, 158), (162, 176), (154, 192)], fill=(34, 25, 19, 225), width=4)
    d5.line([(86, 190), (132, 166)], fill=(48, 33, 22, 240), width=6)
    d5.line([(126, 196), (176, 174)], fill=(60, 42, 28, 240), width=5)
    scree = [(74, 178, 12, 6, (156, 142, 118)), (89, 186, 9, 5, (128, 114, 94)), (102, 178, 11, 7, (146, 132, 108)),
             (115, 189, 13, 6, (162, 148, 124)), (131, 183, 9, 6, (138, 92, 70)), (144, 192, 12, 6, (150, 136, 112)),
             (160, 184, 10, 5, (132, 118, 98)), (173, 194, 8, 5, (144, 96, 74)), (96, 196, 8, 4, (118, 104, 86)),
             (156, 198, 9, 5, (122, 108, 90))]
    for sx, sy, sw, sh, scol in scree:
        d5.polygon([(sx, sy), (sx + sw, sy - 3), (sx + sw + 2, sy + sh), (sx + 2, sy + sh + 1)],
                   fill=(*scol, 235), outline=(52, 40, 30, 210))
    _paste_cell(sheet, 5, c5)

    # 6: ruin_rubble_pile
    n6 = _fbm_l(rng, (12.0, 4.0), (0.6, 0.4))
    m6 = _organic_mask(92, 42, 128, 186, n6, 0.22, 5.0)
    rgb6 = _relief_shade(m6, _textured_fill((116, 100, 80), n6, 0.24), (218, 198, 160), (36, 28, 20), 0.62)
    c6 = Image.merge("RGBA", (*rgb6.split(), m6.point(lambda p: int(p * 0.90))))
    d6 = ImageDraw.Draw(c6)
    for i in range(22):
        bx = 70 + (i * 19 + (i % 3) * 5) % 112
        by = 160 + (i * 13 + (i % 2) * 6) % 42
        sz = 8 + (i * 7) % 7
        col = (166 - (i % 4) * 18, 150 - (i % 4) * 16, 126 - (i % 4) * 14, 240)
        d6.polygon([(bx, by), (bx + sz, by - 3), (bx + sz + 2, by + sz // 2 + 2), (bx + 1, by + sz // 2 + 3)],
                   fill=col, outline=(52, 42, 32, 225))
    d6.line([(74, 184), (138, 144)], fill=(42, 30, 22, 250), width=7)
    d6.line([(122, 198), (186, 162)], fill=(54, 38, 26, 250), width=6)
    _paste_cell(sheet, 6, c6)

    # 7: smoke_plume_light (wind-sheared multi-lobe gouache wisps)
    n7 = _fbm_l(rng, (14.0, 5.0, 1.8), (0.55, 0.30, 0.15))
    h7 = Image.new("L", (CELL, CELL), 0)
    for i in range(14):
        t = i / 13.0
        px = 110 + t * 62 + math.sin(i * 1.9) * 11
        py = 178 - t * 118 + math.cos(i * 1.3) * 7
        rx = 22 + t * 24 + (i % 3) * 6
        ry = 15 + t * 14
        k_w = (0.52 - t * 0.30) * (0.85 if i % 2 else 1.0)
        pm = _organic_mask(rx, ry, px, py, n7, 0.34, 8.5).point(lambda p, w=k_w: int(p * w))
        h7 = ImageChops.lighter(h7, pm)
    s7_rgb = _relief_shade(h7, _textured_fill((150, 148, 142), n7, 0.18), (228, 226, 220), (68, 72, 78), 0.62)
    _paste_cell(sheet, 7, Image.merge("RGBA", (*s7_rgb.split(), h7)))

    # 8: smoke_fire_plume (ember base + ragged flickering flame tongues + dense turbulent soot plume)
    n8 = _fbm_l(rng, (12.0, 4.0, 1.6), (0.50, 0.35, 0.15))
    h8 = Image.new("L", (CELL, CELL), 0)
    for i in range(16):
        t = i / 15.0
        px = 114 + t * 66 + math.sin(i * 2.1) * 12
        py = 174 - t * 124 + math.cos(i * 1.7) * 8
        rx = 26 + t * 28 + (i % 3) * 5
        ry = 18 + t * 16
        k_w = max(0.18, (0.88 - t * 0.48))
        pm = _organic_mask(rx, ry, px, py, n8, 0.34, 7.5).point(lambda p, w=k_w: int(p * w))
        h8 = ImageChops.lighter(h8, pm)
    s8_rgb = _relief_shade(h8, _textured_fill((68, 60, 56), n8, 0.22), (144, 128, 114), (24, 22, 24), 0.64)
    c8 = Image.merge("RGBA", (*s8_rgb.split(), h8))
    glow = _organic_mask(34, 26, 116, 174, n8, 0.22, 11.0)
    c8.alpha_composite(Image.merge("RGBA", (*_textured_fill((236, 78, 24), n8, 0.14).split(),
                                          glow.point(lambda p: int(p * 0.78)))))
    # Dynamic flame licks instead of solid oval
    fl = Image.new("RGBA", (CELL, CELL), (0, 0, 0, 0))
    dfl = ImageDraw.Draw(fl)
    dfl.polygon([(98, 184), (108, 152), (114, 166), (120, 142), (126, 162), (134, 154), (134, 184)],
                fill=(255, 162, 48, 225))
    dfl.polygon([(106, 182), (114, 160), (119, 170), (124, 154), (129, 182)],
                fill=(255, 228, 124, 240))
    c8.alpha_composite(fl.filter(ImageFilter.GaussianBlur(1.5)))
    _paste_cell(sheet, 8, c8)

    # 9: sail_damage_patch (ragged cannon-torn sail canvas tears + hanging stays)
    c9 = _new_cell()
    d9 = ImageDraw.Draw(c9)
    d9.polygon([(74, 70), (96, 76), (118, 84), (109, 98), (114, 112), (98, 122), (88, 108), (78, 96)],
               fill=(38, 29, 22, 195), outline=(88, 68, 46, 185))
    d9.polygon([(142, 112), (166, 118), (184, 126), (176, 144), (179, 162), (156, 168), (144, 152), (132, 144)],
               fill=(36, 27, 20, 200), outline=(88, 68, 46, 185))
    d9.line([(68, 170), (176, 134)], fill=(54, 38, 26, 195), width=5)
    d9.line([(108, 60), (124, 186)], fill=(66, 48, 32, 180), width=4)
    _paste_cell(sheet, 9, c9)

    # 10: muster_camp_tents (textured linen canvas tents + stacked muskets + camp pennant)
    c10 = Image.merge("RGBA", (*_textured_fill((44, 36, 26), n0, 0.10).split(),
                               _organic_mask(88, 24, 132, 178, n0, 0.14, 7.0).point(lambda p: int(p * 0.45))))
    d10 = ImageDraw.Draw(c10)
    d10.polygon([(46, 182), (86, 104), (128, 182)], fill=(234, 224, 200, 255), outline=(90, 74, 54, 235))
    d10.polygon([(86, 104), (128, 182), (104, 186)], fill=(192, 179, 148, 255))
    d10.polygon([(78, 182), (86, 146), (95, 182)], fill=(64, 50, 36, 255))
    d10.polygon([(134, 174), (168, 110), (206, 174)], fill=(226, 216, 190, 255), outline=(90, 74, 54, 235))
    d10.polygon([(168, 110), (206, 174), (182, 178)], fill=(182, 168, 138, 255))
    d10.polygon([(161, 174), (168, 144), (176, 174)], fill=(64, 50, 36, 255))
    d10.line([(128, 182), (128, 86)], fill=(86, 68, 46, 255), width=4)
    d10.polygon([(128, 86), (172, 97), (128, 108)], fill=(178, 60, 50, 255), outline=(82, 54, 38, 235))
    d10.rounded_rectangle((112, 166, 126, 182), radius=3, fill=(134, 98, 62, 255), outline=(60, 44, 28, 240), width=2)
    _paste_cell(sheet, 10, c10)

    # 11: scorch_craters_multi
    n11 = _fbm_l(rng, (14.0, 5.0, 2.0), (0.55, 0.30, 0.15))
    m11 = _organic_mask(96, 62, 128, 136, n11, 0.26, 9.0)
    h11 = m11.copy()
    for cx_m, cy_m, rx_m, ry_m in ((88, 120, 32, 20), (160, 128, 28, 18), (122, 164, 30, 20)):
        hole = _organic_mask(rx_m, ry_m, cx_m, cy_m, n11, 0.20, 3.0)
        h11 = ImageChops.subtract(h11, hole.point(lambda p: int(p * 0.58)))
    rgb11 = _relief_shade(h11, _textured_fill((58, 47, 35), n11, 0.24), (186, 164, 128), (24, 18, 14), 0.74)
    _paste_cell(sheet, 11, Image.merge("RGBA", (*rgb11.split(), m11.point(lambda p: int(p * 0.86)))))

    return sheet.resize((512, 512), Image.Resampling.LANCZOS)


def _draw_cottage(d: ImageDraw.ImageDraw, x: int, y: int, w: int, h: int,
                  wall_col: tuple[int, int, int], roof_col: tuple[int, int, int], lit_roof: tuple[int, int, int]) -> None:
    """Draw a miniature copperplate-textured annex cottage matching EW4 artwork scale."""
    d.rectangle((x + 3, y + h, x + w + 5, y + h + 5), fill=(44, 36, 26, 95))
    d.polygon([(x, y + h // 2), (x + w // 2, y + 3), (x + w, y + h // 2), (x + w, y + h), (x, y + h)],
              fill=(*wall_col, 248), outline=(72, 56, 42, 235))
    d.rectangle((x + w * 2 // 3, y + h // 2, x + w, y + h),
                fill=(max(0, wall_col[0] - 28), max(0, wall_col[1] - 26), max(0, wall_col[2] - 22), 248))
    # Roof NW warm slope vs SE shaded slope
    d.polygon([(x - 3, y + h // 2 + 2), (x + w // 2, y), (x + w // 2 + 6, y + h // 2 + 2)],
              fill=(*lit_roof, 252), outline=(68, 52, 38, 235))
    d.polygon([(x + w // 2, y), (x + w + 3, y + h // 2 + 2), (x + w // 2 + 6, y + h // 2 + 2)],
              fill=(*roof_col, 252), outline=(68, 52, 38, 235))
    # Tiny dark door & warm windows
    d.rectangle((x + w // 3, y + h - 9, x + w // 3 + 5, y + h), fill=(68, 52, 38, 240))
    d.rectangle((x + 5, y + h // 2 + 4, x + 9, y + h // 2 + 9), fill=(76, 62, 48, 220))


def build_settlement_tiers_sheet(rng: random.Random) -> Image.Image:
    sheet = Image.new("RGBA", (CANVAS_SIZE, CANVAS_SIZE), (0, 0, 0, 0))

    # 0..2: Prosperity skirts with copperplate cottages, gardens & cobblestone stalls
    for idx, mode in ((0, "depressed"), (1, "standard"), (2, "thriving")):
        n = _fbm_l(rng, (14.0, 5.0), (0.6, 0.4))
        pad = _organic_mask(96, 38, 128, 166, n, 0.22, 9.0)
        if mode == "depressed":
            col, a_f = (102, 90, 72), 0.56
        elif mode == "standard":
            col, a_f = (156, 142, 114), 0.60
        else:
            col, a_f = (192, 174, 134), 0.72
        cell = Image.merge("RGBA", (*_textured_fill(col, n, 0.20).split(), pad.point(lambda p, f=a_f: int(p * f))))
        d = ImageDraw.Draw(cell)
        if mode == "depressed":
            # Broken timber paddock + weathered hut + muddy wheel ruts
            d.line([(36, 178), (94, 184)], fill=(56, 44, 30, 195), width=3)
            d.line([(164, 178), (218, 172)], fill=(56, 44, 30, 195), width=3)
            _draw_cottage(d, 38, 146, 34, 28, (132, 118, 100), (88, 74, 62), (104, 88, 72))
        elif mode == "standard":
            # Neat orchard tree tufts + two tidy stone cottages
            for tx, ty in ((24, 170), (232, 166)):
                d.ellipse((tx - 9, ty - 9, tx + 9, ty + 9), fill=(96, 118, 74, 210), outline=(56, 70, 44, 180))
            _draw_cottage(d, 32, 142, 36, 32, (216, 202, 176), (154, 78, 56), (186, 100, 74))
            _draw_cottage(d, 188, 140, 34, 30, (206, 192, 166), (144, 72, 52), (174, 92, 68))
        else:
            # Golden terraced crop rows + leafy avenue + busy market awnings + warm lantern pools
            for row_s in range(0, 18, 5):
                d.line([(18, 184 + row_s), (86, 178 + row_s)], fill=(208, 174, 86, 185), width=3)
                d.line([(170, 184 + row_s), (238, 178 + row_s)], fill=(198, 164, 78, 185), width=3)
            for tx, ty in ((16, 168), (84, 176), (172, 174), (240, 164)):
                d.ellipse((tx - 8, ty - 8, tx + 8, ty + 8), fill=(102, 128, 76, 225), outline=(54, 68, 42, 190))
            _draw_cottage(d, 26, 136, 40, 34, (226, 214, 188), (168, 82, 58), (202, 108, 78))
            _draw_cottage(d, 190, 136, 38, 34, (220, 208, 182), (82, 98, 112), (108, 126, 142))
            # Market stalls foreground
            d.polygon([(74, 182), (98, 168), (124, 168), (126, 186), (74, 189)],
                      fill=(196, 86, 64, 245), outline=(72, 54, 38, 225))
            d.polygon([(132, 168), (160, 168), (182, 182), (130, 187)],
                      fill=(216, 166, 70, 245), outline=(72, 54, 38, 225))
            d.ellipse((94, 172, 103, 181), fill=(255, 232, 148, 255))
            d.ellipse((152, 172, 161, 181), fill=(255, 232, 148, 255))
        _paste_cell(sheet, idx, cell)

    # 3..7: Five cultural plinth pads (warm NW sunlit ashlar/timber terrace curving naturally into soil)
    plinths = [
        (3, (182, 168, 142), (110, 98, 80), "oval"),
        (4, (158, 134, 102), (88, 70, 50), "timber"),
        (5, (214, 198, 164), (126, 112, 86), "oval"),
        (6, (192, 178, 156), (96, 86, 72), "diamond"),
        (7, (186, 134, 106), (104, 66, 50), "oval"),
    ]
    for idx, fill_col, rim_col, shape_kind in plinths:
        n = _fbm_l(rng, (10.0, 3.5), (0.6, 0.4))
        pad = Image.new("L", (CELL, CELL), 0)
        dp = ImageDraw.Draw(pad)
        if shape_kind == "diamond":
            dp.polygon([(40, 160), (128, 122), (216, 160), (128, 198)], fill=235)
        else:
            dp.ellipse((42, 126, 214, 194), fill=235)
        pad_h = pad.filter(ImageFilter.GaussianBlur(5.0))
        base = _textured_fill(fill_col, n, 0.16)
        db = ImageDraw.Draw(base)
        if shape_kind == "timber":
            for py_l in range(132, 192, 12):
                db.line([(46, py_l), (210, py_l)], fill=rim_col, width=2)
        else:
            for py_l in range(132, 190, 14):
                db.line([(46, py_l), (210, py_l)], fill=rim_col, width=1)
                shift = 12 if (py_l // 14) % 2 else 0
                for px_l in range(48 + shift, 208, 24):
                    db.line([(px_l, py_l), (px_l, py_l + 14)], fill=rim_col, width=1)
        lit = _relief_shade(pad_h, base, (238, 224, 194), (62, 52, 40), strength=0.58)
        alpha = pad_h.point(lambda p: 0 if p < 28 else min(225, int((p - 28) * 1.35)))
        _paste_cell(sheet, idx, Image.merge("RGBA", (*lit.split(), alpha)))

    # 8, 9: Harbor stone quay & timber jetty facing +E with cyan-white surf wake
    for idx, kind in ((8, "stone"), (9, "timber")):
        cell = _new_cell()
        foam = _new_cell()
        df = ImageDraw.Draw(foam)
        df.rounded_rectangle((122, 102, 214, 156), radius=14, outline=(220, 242, 245, 115), width=6)
        cell.alpha_composite(foam.filter(ImageFilter.GaussianBlur(4.0)))
        d = ImageDraw.Draw(cell)
        if kind == "stone":
            d.rounded_rectangle((126, 113, 206, 152), radius=5, fill=(28, 46, 58, 115))
            d.rounded_rectangle((124, 108, 204, 146), radius=5, fill=(176, 164, 142, 255),
                                outline=(66, 54, 42, 255), width=3)
            d.line([(127, 111), (201, 111)], fill=(224, 214, 192, 235), width=3)
            for jx in range(138, 200, 14):
                d.line([(jx, 110), (jx, 144)], fill=(116, 104, 86, 200), width=2)
            for by in (114, 140):
                d.ellipse((190, by - 4, 199, by + 5), fill=(68, 56, 44, 255))
                d.ellipse((191, by - 4, 197, by + 2), fill=(114, 98, 80, 255))
        else:
            d.rounded_rectangle((126, 115, 206, 149), radius=4, fill=(28, 44, 54, 115))
            d.rounded_rectangle((124, 112, 204, 142), radius=3, fill=(138, 108, 74, 255),
                                outline=(64, 46, 28, 255), width=3)
            for px_p in range(132, 200, 11):
                d.line([(px_p, 113), (px_p, 141)], fill=(78, 56, 36, 230), width=2)
                d.line([(px_p + 2, 114), (px_p + 2, 140)], fill=(186, 152, 108, 210), width=2)
            for py_b in (111, 143):
                for bx in (152, 178, 198):
                    d.ellipse((bx - 4, py_b - 4, bx + 4, py_b + 4), fill=(76, 56, 36, 255), outline=(44, 32, 20, 255))
        _paste_cell(sheet, idx, cell)

    return sheet.resize((512, 512), Image.Resampling.LANCZOS)


def generate_all(out_dir: Path) -> dict[str, tuple[int, int]]:
    out_dir.mkdir(parents=True, exist_ok=True)
    rng = random.Random(1805)
    sizes: dict[str, tuple[int, int]] = {}
    for name, fn in (
        ("v25-decals.png", build_decals_sheet),
        ("v25-trenches.png", build_trenches_sheet),
        ("v25-settlement-tiers.png", build_settlement_tiers_sheet),
    ):
        img = fn(rng)
        target = out_dir / name
        img.save(target, optimize=True)
        sizes[name] = img.size
    return sizes


if __name__ == "__main__":
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        res = generate_all(Path(tmp))
        for k, sz in res.items():
            print(k, sz)
