"""Print the historical chart and battlefield with the same four engraved materials."""
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageOps, ImageStat

MATERIALS = Path(__file__).resolve().parents[1] / "assets_global/cartography_materials.jpg"


def material(index, size, patch_width):
    with Image.open(MATERIALS) as plate:
        w, h = plate.width // 2, plate.height // 2
        x, y = index % 2 * w, index // 2 * h
        patch = plate.crop((x+3, y+3, x+w-3, y+h-3))
    patch = patch.resize((patch_width, patch_width//2), Image.Resampling.LANCZOS)
    repeat = Image.new("RGB", (patch.width*2, patch.height*2))
    repeat.paste(patch, (0,0))
    repeat.paste(ImageOps.mirror(patch), (patch.width,0))
    repeat.paste(ImageOps.flip(repeat.crop((0,0,repeat.width,patch.height))), (0,patch.height))
    surface = Image.new("RGB", size)
    for y in range(0, size[1], repeat.height):
        for x in range(0, size[0], repeat.width):
            surface.paste(repeat, (x,y))
    return surface


def printed_ink(surface, index, patch_width, strength):
    value = material(index, surface.size, patch_width).convert("L")
    mean = ImageStat.Stat(value).mean[0]
    ink = value.point(lambda p: round(128 + (p-mean)*strength))
    return ImageChops.add(surface, ink.convert("RGB"), offset=-128)


def battle_paper(coast, columns, terrain):
    # The image shares the coastal overlay's origin (-64,-90) in battlefield units.
    size = (coast.width*2, coast.height*2)
    classes = Image.new("L",size)
    grid = ImageDraw.Draw(classes)
    for tile, kind in enumerate(terrain):
        row, col = divmod(tile,columns)
        x = col*32 + (16 if row%2==0 else 32)
        y = row*27+18
        grid.polygon([(x,y-18),(x+16,y-9),(x+16,y+9),(x,y+18),
                      (x-16,y+9),(x-16,y-9)], fill=kind)
    land = material(0,size,380)
    hills = material(2,size,244)
    forest = material(3,size,252)
    def coverage(kinds):
        return classes.point(lambda v: 255 if v in kinds else 0).filter(ImageFilter.GaussianBlur(3))
    land.paste(forest, (0,0), coverage({2,3,4,5,6}))
    land.paste(Image.blend(land,hills,.60), (0,0), coverage({8}))
    land.paste(ImageOps.colorize(hills.convert("L"),"#4e5145","#e3dfc8"), (0,0), coverage({9}))
    sand = ImageOps.colorize(land.convert("L"),"#a48351","#ecdeb3")
    land.paste(sand, (0,0), coverage({7}))
    water = coast.convert("RGB").resize(size, Image.Resampling.BILINEAR)
    sea = material(1,size,340)
    water = Image.blend(water,sea,.44)
    water = printed_ink(water,1,340,.32)
    return land, water, coast.getchannel("A").resize(size, Image.Resampling.BILINEAR)

