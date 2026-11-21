"""Use observed precipitation to keep wet terrain out of the world's procedural desert belt."""
from pathlib import Path

import numpy as np
from PIL import Image
from scipy.ndimage import map_coordinates

GRID = Path(__file__).resolve().parents[1]/"assets_global/annual-rainfall.png"


def refine_dry_terrain(terrain, projection, width, height):
    from board_surface import elevation
    ids=np.flatnonzero(np.isin(terrain,[2,7]))
    row,col=np.divmod(ids,width)
    lat=np.array([projection.v_to_lat(v/(height-1)) for v in row])
    lon=np.array([projection.u_to_lon((x+.5*(y%2))/width) for x,y in zip(col,row)])
    with Image.open(GRID) as file:
        rain=np.asarray(file,dtype=float)
    # Wrap the longitude before bilinear sampling across the date line.
    padded=np.pad(rain,((0,0),(1,1)),mode="wrap")
    amount=map_coordinates(padded,[(90-lat)/2.5-.5,(lon+180)%360/2.5+.5],order=1,mode="nearest")
    wet=amount>500
    ids,lon,lat,amount=ids[wet],lon[wet],lat[wet],amount[wet]
    height_samples=[elevation(lon+dx,lat+dy) for dx,dy in ((-.14,0),(.14,0),(0,-.14),(0,.14))]
    relief=np.ptp(height_samples,axis=0)
    # Low floodplains remain open. Wetter rolling slopes carry woodland and rises.
    for tile,span,rainfall,latitude in zip(ids,relief,amount,lat):
        terrain[tile]=8 if span>210 else (5 if abs(latitude)<20 else 4) if span>65 and rainfall>1000 else 0


def prepare(source):
    import h5py
    with h5py.File(source) as f:
        if f["precip"].shape!=(12,72,144) or f["precip"].attrs["units"]!=b"mm/day":
            raise ValueError("Expected GPCP v2.3 monthly climatology in mm/day")
        if (f["lat"][0],f["lon"][0])!=(-88.75,1.25):
            raise ValueError("Unexpected precipitation grid origin")
        days=[31,28.25,31,30,31,30,31,31,30,31,30,31]
        annual=np.tensordot(days,f["precip"][:],axes=1)
    if not np.isfinite(annual).all() or annual.min()<0 or annual.max()>24000:
        raise ValueError("Annual rainfall outside the representable range")
    image=np.roll(annual[::-1],72,axis=1)
    Image.fromarray(np.uint16(np.rint(image))).save(GRID)


if __name__=="__main__":
    import argparse
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("source",type=Path)
    prepare(cli.parse_args().source)
