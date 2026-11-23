"""World projection, polygon queries and deterministic terrain noise."""
from __future__ import annotations

import math

def _periodic_gauss(lon_deg: float, center_deg: float, sigma_deg: float) -> float:
    d = ((lon_deg - center_deg + 180.0) % 360.0) - 180.0
    return math.exp(-(d * d) / (2.0 * sigma_deg * sigma_deg))


def _gauss(x: float, center: float, sigma: float) -> float:
    d = x - center
    return math.exp(-(d * d) / (2.0 * sigma * sigma))


class FocalProjection:
    """Smooth continuous monotonic lon/lat <-> [0,1]^2 mapping."""

    LAT_MIN = -55.0
    LAT_MAX = 71.0

    def __init__(self, steps: int = 2048, *, campaign: bool = False) -> None:
        self.steps = steps
        # Longitude density bumps (periodic across -180/+180)
        lon_xs = [-180.0 + 360.0 * i / steps for i in range(steps + 1)]
        lon_dens = []
        for lon in lon_xs:
            w = (
                1.0
                + 2.7 * _periodic_gauss(lon, 11.0, 20.0)    # Western & Central Europe
                + 1.35 * _periodic_gauss(lon, 78.0, 14.0)   # India
                + 1.65 * _periodic_gauss(lon, 115.0, 18.0)  # China / Japan / Korea
                + 1.25 * _periodic_gauss(lon, -79.0, 18.0)  # Eastern North America
            )
            if campaign:
                w = (1 + 6.7*_periodic_gauss(lon,9,18) + 9.2*_periodic_gauss(lon,-75,7)
                     + 3*_periodic_gauss(lon,82,13) + 3.5*_periodic_gauss(lon,115,16))
            lon_dens.append(w)
        self.lon_cum = [0.0]
        for i in range(steps):
            self.lon_cum.append(self.lon_cum[-1] + 0.5 * (lon_dens[i] + lon_dens[i + 1]))
        tot_lon = self.lon_cum[-1]
        self.lon_u = [c / tot_lon for c in self.lon_cum]
        self.lon_xs = lon_xs

        # Latitude density bumps (clipped -55..+71)
        lat_xs = [self.LAT_MIN + (self.LAT_MAX - self.LAT_MIN) * i / steps for i in range(steps + 1)]
        lat_dens = []
        for lat in lat_xs:
            w = (
                1.0
                + 1.75 * _gauss(lat, 47.0, 14.0)   # Europe / N. China / N. USA belt
                + 0.85 * _gauss(lat, 24.0, 12.0)   # India / Egypt / Caribbean / S. China belt
            )
            if campaign:
                w=1 + 3.7*_gauss(lat,45,10) + 1.8*_gauss(lat,22,13)
            lat_dens.append(w)
        self.lat_cum = [0.0]
        for i in range(steps):
            self.lat_cum.append(self.lat_cum[-1] + 0.5 * (lat_dens[i] + lat_dens[i + 1]))
        tot_lat = self.lat_cum[-1]
        # Note v=0 is north (+71), v=1 is south (-55) for screen/map top-down coordinates
        self.lat_v_asc = [c / tot_lat for c in self.lat_cum]
        self.lat_xs = lat_xs

    @classmethod
    def theater_1805(cls):
        # Widen key contested tactical corridors across disjoint intervals while keeping
        # all global anchor tiles (Paris, NED, Upper Danube, Trafalgar, Haiti, Mauritius) fixed.
        projection = cls(campaign=True)
        lon_strips = (
            ((-98.5, -98.5), (-93.0, -94.0), (-85.5, -84.5), (-82.8, -82.8)),     # New Spain / Gulf / Mississippi
            ((-5.6, -5.6), (-3.8, -4.5), (-0.4, 0.3), (1.7, 1.7)),               # Iberia / Pyrenees
            ((5.0, 5.0), (9.0, 7.0), (18.0, 20.0), (26.0, 26.0)),                # Upper Danube
            ((29.5, 29.5), (41.0, 44.5), (58.0, 58.0)),                          # E. Europe / Anatolia / Levant / Persia
            ((71.0, 71.0), (75.5, 74.3), (81.5, 82.6), (86.0, 86.0)),            # Punjab / Deccan / Ganges (India)
            ((95.0, 95.0), (101.0, 99.5), (121.6, 123.5), (126.5, 126.5)),       # Mekong / China Plains & Coast
        )
        lon_table = projection.lon_u.copy()
        for i, longitude in enumerate(projection.lon_xs):
            for strip in lon_strips:
                matched = False
                for (west, left), (east, right) in zip(strip, strip[1:]):
                    if west <= longitude <= east:
                        fraction = (longitude - west) / (east - west)
                        lon_table[i] = projection.lon_to_u(left + fraction * (right - left))
                        matched = True
                        break
                if matched:
                    break
        if any(a > b for a, b in zip(lon_table, lon_table[1:])):
            raise ValueError("Non-monotonic theater_1805 longitude projection")
        projection.lon_u = lon_table

        lat_strips = (
            ((20.0, 20.0), (23.0, 22.3), (28.2, 29.0), (30.5, 30.5)),            # S. China / N. India / Egypt / Persian Gulf
            ((41.6, 41.6), (43.0, 42.5), (45.2, 45.4), (45.8, 45.8)),            # Po Valley / Apennines / Balkans
        )
        lat_table = projection.lat_v_asc.copy()
        for i, latitude in enumerate(projection.lat_xs):
            for strip in lat_strips:
                matched = False
                for (south, lo), (north, hi) in zip(strip, strip[1:]):
                    if south <= latitude <= north:
                        fraction = (latitude - south) / (north - south)
                        # lat_v_asc is ascending (-55 -> 0.0, +71 -> 1.0), inverse of lat_to_v.
                        lat_table[i] = 1.0 - projection.lat_to_v(lo + fraction * (hi - lo))
                        matched = True
                        break
                if matched:
                    break
        if any(a > b for a, b in zip(lat_table, lat_table[1:])):
            raise ValueError("Non-monotonic theater_1805 latitude projection")
        projection.lat_v_asc = lat_table
        return projection

    def lon_to_u(self, lon: float) -> float:
        lon_w = ((lon + 180.0) % 360.0) - 180.0
        t = (lon_w + 180.0) / 360.0 * self.steps
        i = min(self.steps - 1, max(0, int(t)))
        f = t - i
        return self.lon_u[i] * (1.0 - f) + self.lon_u[i + 1] * f

    def lat_to_v(self, lat: float) -> float:
        clamped = min(self.LAT_MAX, max(self.LAT_MIN, lat))
        t = (clamped - self.LAT_MIN) / (self.LAT_MAX - self.LAT_MIN) * self.steps
        i = min(self.steps - 1, max(0, int(t)))
        f = t - i
        v_asc = self.lat_v_asc[i] * (1.0 - f) + self.lat_v_asc[i + 1] * f
        return 1.0 - v_asc

    def u_to_lon(self, u: float) -> float:
        u = u % 1.0
        # Binary search
        lo, hi = 0, self.steps
        while lo + 1 < hi:
            mid = (lo + hi) // 2
            if self.lon_u[mid] <= u:
                lo = mid
            else:
                hi = mid
        span = self.lon_u[lo + 1] - self.lon_u[lo]
        f = 0.0 if span <= 1e-12 else (u - self.lon_u[lo]) / span
        return -180.0 + (lo + f) / self.steps * 360.0

    def v_to_lat(self, v: float) -> float:
        v_asc = 1.0 - min(1.0, max(0.0, v))
        lo, hi = 0, self.steps
        while lo + 1 < hi:
            mid = (lo + hi) // 2
            if self.lat_v_asc[mid] <= v_asc:
                lo = mid
            else:
                hi = mid
        span = self.lat_v_asc[lo + 1] - self.lat_v_asc[lo]
        f = 0.0 if span <= 1e-12 else (v_asc - self.lat_v_asc[lo]) / span
        return self.LAT_MIN + (lo + f) / self.steps * (self.LAT_MAX - self.LAT_MIN)

    def to_hex(self, lon: float, lat: float, width: int, height: int) -> tuple[int, int]:
        u = self.lon_to_u(lon)
        v = self.lat_to_v(lat)
        row = min(height - 1, max(0, int(round(v * (height - 1)))))
        shift = 0.5 / width if (row & 1) else 0.0
        col = int(round((u - shift) * width)) % width
        return col, row

    def hex_center_uv(self, col: int, row: int, width: int, height: int) -> tuple[float, float]:
        shift = 0.5 if (row & 1) else 0.0
        u = ((col + shift) / width) % 1.0
        v = row / max(1, height - 1)
        return u, v

def _point_in_ring(x: float, y: float, ring: list[list[float]]) -> bool:
    inside = False
    n = len(ring)
    if n < 3:
        return False
    x1, y1 = ring[-1][0], ring[-1][1]
    for pt in ring:
        x2, y2 = pt[0], pt[1]
        if (y2 > y) != (y1 > y):
            x_int = (x1 - x2) * (y - y2) / (y1 - y2) + x2
            if x < x_int:
                inside = not inside
        x1, y1 = x2, y2
    return inside


def _point_in_poly(x: float, y: float, coords: list) -> bool:
    if not _point_in_ring(x, y, coords[0]):
        return False
    for hole in coords[1:]:
        if _point_in_ring(x, y, hole):
            return False
    return True


def _dist_seg(px: float, py: float, x0: float, y0: float, x1: float, y1: float) -> float:
    vx, vy = x1 - x0, y1 - y0
    wx, wy = px - x0, py - y0
    l2 = vx * vx + vy * vy
    t = 0.0 if l2 <= 1e-12 else min(1.0, max(0.0, (wx * vx + wy * vy) / l2))
    dx, dy = px - (x0 + t * vx), py - (y0 + t * vy)
    return math.hypot(dx, dy)


def _hash2(ix: int, iy: int) -> float:
    n = (ix * 374761393 + iy * 668265263) & 0xFFFFFFFF
    n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((n ^ (n >> 16)) & 0xFFFFFF) / 16777216.0


def _value_noise(x: float, y: float) -> float:
    ix, iy = math.floor(x), math.floor(y)
    fx, fy = x - ix, y - iy
    ux = fx * fx * (3.0 - 2.0 * fx)
    uy = fy * fy * (3.0 - 2.0 * fy)
    a = _hash2(ix, iy)
    b = _hash2(ix + 1, iy)
    c = _hash2(ix, iy + 1)
    d = _hash2(ix + 1, iy + 1)
    return (a * (1 - ux) + b * ux) * (1 - uy) + (c * (1 - ux) + d * ux) * uy


def _fbm(x: float, y: float, octaves: int = 4) -> float:
    val = 0.0
    amp = 0.5
    freq = 1.0
    for _ in range(octaves):
        val += amp * _value_noise(x * freq, y * freq)
        freq *= 2.03
        amp *= 0.5
    return val


