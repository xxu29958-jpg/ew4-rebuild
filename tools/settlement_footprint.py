"""Let the ground at the foot of a printed building show through the ink."""
import numpy as np
from PIL import Image
from scipy import ndimage


def soften_foundation(image, *, open_ground=False, waterfront=False):
    pixels = np.array(image.convert("RGBA"))
    height, width = pixels.shape[:2]
    y, x = np.indices((height, width))
    alpha = pixels[:, :, 3].astype(float) / 255
    inside = alpha > .22
    if not inside.any():
        raise ValueError("Empty building silhouette")

    # Follow the wall or field margin in each column. A horizontal fade cuts
    # diagonal quays in half and leaves matte around the uphill corner.
    base = np.max(np.where(inside, y, -1), axis=0)
    bottom = ndimage.median_filter(base, size=max(3, width // 90))
    depth = bottom[None, :] - y
    foot = np.clip((y / height - .45) / .30, 0, 1)
    rim = ndimage.distance_transform_edt(np.pad(inside, 1))[1:-1, 1:-1]
    # Cream paper caught along the outside of a cutout reads as a white keyline.
    # Pull pigment from just inside that edge, preserving bright interior masonry.
    interior = rim > max(2.5, width * .016)
    if interior.any():
        _, (iy, ix) = ndimage.distance_transform_edt(~interior, return_indices=True)
        rgb = pixels[:, :, :3].astype(float)
        neighbor = rgb[iy, ix]
        excess = (rgb-neighbor).mean(axis=2)
        matte = np.clip((excess-12)/30, 0, 1) * np.clip(1-rim/(width*.023), 0, 1) * inside
        pixels[:, :, :3] = np.rint(rgb + (neighbor-rgb)*matte[:, :, None]).astype(np.uint8)
    feather = width * (.074 if open_ground else .041)
    broken = 1 + .18 * np.sin(x * .13 + y * .07) + .10 * np.sin(y * .23 - x * .17)
    opacity = np.clip(depth / (feather * broken), 0, 1)
    side = np.clip((rim - width * .003) / (feather * .65), 0, 1)
    edge = np.minimum(opacity, side)
    if open_ground:
        # Fade the exposed soil around paths and crops at the sides as well.
        margin = np.clip(np.minimum(x, width - 1 - x) / (width * .21), 0, 1)
        foot = np.maximum(foot, .65 * (1 - margin))
    alpha *= 1 - foot * (1 - edge * edge * (3 - 2 * edge))
    if waterfront:
        red, green, blue = pixels[:, :, :3].astype(float).transpose(2, 0, 1)
        water = np.clip((blue - red + 1) / 13, 0, 1) * np.clip((green-red+3)/10,0,1)
        alpha *= 1 - foot * water
    pixels[:, :, 3] = np.rint(alpha * 255).astype(np.uint8)
    return Image.fromarray(pixels)

