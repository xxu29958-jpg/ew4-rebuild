"""Draw the original river network as curves through its crossings and junctions."""
from collections import defaultdict
from math import ceil, hypot, pi, sin
from PIL import Image, ImageDraw, ImageFilter

# Twice the coarse grid coordinate keeps every shared hex corner integral.
CORNERS = ((16, -9), (16, 9), (0, 18), (-16, 9), (-16, -9), (0, -18), (16, -9))


def river_pixels(corners, scale):
    midpoints = [((a[0]+b[0])/2, (a[1]+b[1])/2) for a, b in zip(corners, corners[1:])]
    knots = [corners[0], *midpoints, corners[-1]]
    pixels = []
    for i, (a, b) in enumerate(zip(knots, knots[1:])):
        previous = knots[max(i-1, 0)]
        following = knots[min(i+2, len(knots)-1)]
        dx, dy = b[0]-a[0], b[1]-a[1]
        length = max(hypot(dx, dy), 1.)
        samples = max(4, ceil(length * scale / 5))
        bend = sin((a[0]+b[0])*.19 + (a[1]+b[1])*.13) * min(1.65, length*.095)
        for step in range(samples):
            t = step/samples
            t2, t3 = t*t, t*t*t
            meander = bend * sin(pi*t)**2
            point = []
            for axis, normal in enumerate((-dy/length, dx/length)):
                tangent_a = (b[axis]-previous[axis])*.5
                tangent_b = (following[axis]-a[axis])*.5
                position = ((2*t3-3*t2+1)*a[axis] + (t3-2*t2+t)*tangent_a
                            + (-2*t3+3*t2)*b[axis] + (t3-t2)*tangent_b)
                point.append(round((position + normal*meander)*scale/2))
            pixels.append(tuple(point))
    pixels.append(tuple(round(v*scale/2) for v in knots[-1]))
    return pixels


def stream_mask(edges, width, height, scale):
    neighbours = defaultdict(set)
    for row, values in enumerate(edges):
        for col, mask in enumerate(values):
            if not mask:
                continue
            x, y = col*32 + 16 + 16*(row%2), row*27 + 18
            for side in range(6):
                if mask & (1 << side):
                    a = (x+CORNERS[side][0], y+CORNERS[side][1])
                    b = (x+CORNERS[side+1][0], y+CORNERS[side+1][1])
                    neighbours[a].add(b)
                    neighbours[b].add(a)
    image = Image.new("L", (width*scale, height*scale))
    pen = ImageDraw.Draw(image)
    used = set()
    # Begin with tributary junctions, then handle any isolated closed loops.
    for start in sorted(neighbours, key=lambda p: (len(neighbours[p]) == 2, p)):
        for first in sorted(neighbours[start]):
            a, b = start, first
            chain = [start]
            while tuple(sorted((a, b))) not in used:
                used.add(tuple(sorted((a, b))))
                chain.append(b)
                if len(neighbours[b]) != 2:
                    break
                following = next(n for n in neighbours[b] if n != a)
                a, b = b, following
            if len(chain) > 1:
                pts = river_pixels(chain, scale)
                # Slightly wider trunk reaches along multi-hex rivers with smooth organic anti-aliasing.
                stroke_w = 4 if len(chain) >= 6 else 3
                pen.line(pts, fill=255, width=stroke_w, joint="curve")
    return image.filter(ImageFilter.GaussianBlur(.72))
