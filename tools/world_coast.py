"""Paint the world scenario's coastline from the same hexes used for movement."""
from math import sin
from random import Random

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageOps


def render_coast(destination, columns, rows, terrain):
    # One pixel covers four world units. The rectangle starts at (-64, -90)
    # to include the upper and left halves of the first playable hexes.
    size = ((columns + 1) * 16, ((rows + 1) * 54 + 3) // 4)
    detail_size = tuple(value * 2 for value in size)
    mask = Image.new("L", detail_size)
    grid = ImageDraw.Draw(mask)
    for tile, kind in enumerate(terrain):
        if kind == 1:
            continue
        row, column = divmod(tile, columns)
        x = 16 * column + (8 if row % 2 == 0 else 16)
        y = (row * 54 + 36) / 4
        grid.polygon([(2*x, 2*y-18), (2*x+16, 2*y-9), (2*x+16, 2*y+9),
                      (2*x, 2*y+18), (2*x-16, 2*y+9), (2*x-16, 2*y-9)], fill=255)

    # Round corners and keep narrow straits and single-tile islands legible.
    rng = Random(1805)
    variation = Image.new("L", (detail_size[0]//14+1, detail_size[1]//14+1))
    variation.putdata([rng.randrange(108,149) for _ in range(variation.width*variation.height)])
    contour = ImageChops.add(mask.filter(ImageFilter.GaussianBlur(7.2)),
                             variation.resize(detail_size, Image.Resampling.BICUBIC), offset=-128)
    shelf = mask.filter(ImageFilter.GaussianBlur(19))
    water = ImageOps.colorize(shelf, "#426780", "#98b7ae", mid="#7699a3", midpoint=72)
    waves = ImageDraw.Draw(water)
    for row in range(0, detail_size[1], 9):
        for column in range(0, detail_size[0], 18):
            x, y = column + rng.randrange(12), row + rng.randrange(5)
            if x >= detail_size[0] or y >= detail_size[1] or contour.getpixel((x,y)) > 95:
                continue
            length = rng.randint(5, 12)
            tint = rng.choice((-5, 3, 5, 8))
            color = tuple(channel + tint for channel in water.getpixel((x,y)))
            waves.line([(x+i, y+round(.55*sin(i*3.14/length))) for i in range(length+1)], fill=color)
    # A light breaker, a narrow dark bank and an earth rim separate the two surfaces.
    for low, high, color in [(79,111,"#bad1c9"), (108,136,"#465c5c"), (130,161,"#c5b794")]:
        band = contour.point(lambda value: max(0, min(255, (value-low)*18, (high-value)*18)))
        water.paste(color, (0,0,*detail_size), band)
    water.putalpha(contour.point(lambda value: max(0,min(255,(163-value)*15))))
    water.resize(size, Image.Resampling.LANCZOS).save(destination)

