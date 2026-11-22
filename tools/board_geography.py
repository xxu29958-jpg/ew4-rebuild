"""Georeference the two original boards with towns from the frozen conquest scenarios.
Grid columns count half an extra cell on odd rows. Coordinates are town centres.
"""
from pathlib import Path
import numpy as np
from scipy.interpolate import RBFInterpolator
from world_geography import FocalProjection

ANCHORS = {
79: [
    (267,5.32,60.39),(288,24.94,60.17),(375,30.31,59.94),(428,10.75,59.91),
    (517,18.07,59.33),(730,-3.19,55.95),(842,24.11,56.95),(929,32.05,54.78),
    (1038,-7.73,54.95),(1120,-6.26,53.35),(1143,12.57,55.68),
    (1387,18.65,54.35),(1399,27.57,53.90),(1601,-.13,51.51),(1619,13.40,52.52),
    (1708,21.01,52.23),(1799,30.52,50.45),(1832,-4.14,50.37),(1846,4.35,50.85),
    (1944,19.94,50.06),(2095,14.44,50.08),(2106,24.03,49.84),(2158,2.35,48.86),
    (2227,-4.49,48.39),(2256,16.61,49.20),(2390,-1.55,47.22),(2406,11.58,48.14),
    (2491,16.37,48.21),(2512,30.72,46.48),(2560,8.54,47.38),(2654,19.06,47.49),
    (2713,4.84,45.76),(2783,-.58,44.84),(2799,9.19,45.46),(2980,26.10,44.43),
    (3039,12.32,45.44),(3166,-8.61,41.15),(3266,5.93,43.12),(3339,2.17,41.39),
    (3401,-9.14,38.72),(3409,-3.70,40.42),(3434,12.49,41.90),(3457,28.98,41.01),
    (3674,14.27,40.85),(3763,19.82,41.33),(3877,-6.29,36.53),(4005,23.73,37.98),
    (4225,13.36,38.12),(4272,-6.84,34.02),(4284,-.64,35.70),(4290,3.05,36.75),
    (4300,10.18,36.81)],
55: [
    (231,-89.25,48.38),(650,-71.21,46.81),(812,-73.57,45.50),(928,-69.78,44.31),
    (1026,-76.49,44.23),(1130,-79.39,43.65),(1343,-83.05,42.33),(1367,-71.06,42.36),
    (1498,-87.62,41.89),(1512,-81.69,41.50),(1691,-74.01,40.71),(1906,-75.16,39.95),
    (1934,-90.20,38.63),(2126,-76.61,39.29),(2214,-86.78,36.16),(2401,-76.51,37.24),
    (2427,-92.29,34.75),(2727,-77.94,34.23),(2890,-79.93,32.78),(3050,-81.10,32.08),
    (3418,-90.08,29.95),(3491,-81.31,29.89)],
}

class BoardGeography:
    def __init__(self, columns, rows, projection=None):
        self.columns, self.rows = columns, rows
        if columns not in ANCHORS:
            self.focal=projection if projection is not None else FocalProjection(campaign=True)
        else:
            anchors=ANCHORS[columns]
            xy=[(t%columns+.5*(t//columns%2),t//columns) for t,_,_ in anchors]
            self.fit=RBFInterpolator(np.array(xy),np.array([[lo,la] for t,lo,la in anchors]),
                                     smoothing=1.0,kernel="thin_plate_spline")
    def location(self,x,y):
        if self.columns not in ANCHORS:
            f=self.focal
            lon=np.interp(x/self.columns,f.lon_u,f.lon_xs)
            lat=np.interp(1-y/(self.rows-1),f.lat_v_asc,f.lat_xs)
        else:
            shape=x.shape
            points=np.stack([x.ravel(), y.ravel()],axis=1)
            sample=self.fit(points)
            lon,lat=sample[:,0].reshape(shape),sample[:,1].reshape(shape)
        return lon,lat

