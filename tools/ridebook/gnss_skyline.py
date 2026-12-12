# SPDX-License-Identifier: GPL-3.0-only
"""Offline terrain visibility experiment for scheduled surface track. Use local Copernicus DSM tiles."""
from collections import Counter, defaultdict
from functools import lru_cache
from math import cos, radians
import numpy as np
import rasterio

from acquisition import SYSTEMS, channels
from tunnel_windows import SURFACE

STEP = 5  # azimuth, degrees clockwise from north
EARTH = 6371000.


class Terrain:
    def __init__(self, path):
        self.path = path

    @lru_cache(maxsize=12)
    def tile(self, x, y):
        lat = ('N' if y >= 0 else 'S') + f'{abs(y):02d}'
        lon = ('E' if x >= 0 else 'W') + f'{abs(x):03d}'
        with rasterio.open(self.path / f'Copernicus_DSM_COG_30_{lat}_00_{lon}_00_DEM.tif') as src:
            if src.crs.to_epsg() != 4326 or src.transform.b or src.transform.d:
                raise ValueError('expected geographic Copernicus tiles')
            return src.read(1, masked=True).astype('float32').filled(np.nan), ~src.transform

    def heights(self, lon, lat):
        x, y = np.floor(lon).astype(int), np.floor(lat).astype(int)
        z = np.empty(lon.shape, dtype=float)
        for i in range(x.min(), x.max() + 1):
            for j in range(y.min(), y.max() + 1):
                take = (x == i) & (y == j)
                if take.any():
                    grid, tr = self.tile(i, j)
                    u, v = tr * (lon[take], lat[take])
                    z[take] = grid[np.clip(np.floor(v).astype(int), 0, grid.shape[0]-1),
                                   np.clip(np.floor(u).astype(int), 0, grid.shape[1]-1)]
        return z

    @lru_cache(maxsize=1024)
    def skyline(self, lon, lat):
        # Sample ridges outside the near field. The model omits the train, station roof and nearby trees.
        az = np.radians(np.arange(0, 360, STEP))[:, None]
        d = np.arange(270, 15001, 90)
        angular = np.degrees(d / EARTH)
        x = lon + np.sin(az) * angular / cos(radians(lat))
        y = lat + np.cos(az) * angular
        base = self.heights(np.array([lon]), np.array([lat]))[0] + 2
        dz = self.heights(x, y) - base - d ** 2 / (2 * EARTH)
        return np.maximum(0, np.degrees(np.arctan2(dz, d)).max(axis=1))


def fraction(sky):
    """Solid angle above the terrain as a fraction of the upper hemisphere."""
    return float(np.mean(1 - np.sin(np.radians(sky))))


def sky_profile(terrain, plan):
    samples = []
    for t in range(0, plan.calls[-1][1] + 1, 15):
        if plan.state(t, 0) == SURFACE:
            f = fraction(terrain.skyline(*plan.point(t)))
            if np.isfinite(f):
                samples.append((f, t))
    if not samples:
        return dict(surface_samples=0)
    worst, t = min(samples)
    return dict(surface_samples=len(samples), median_sky_pct=round(100 * np.median([f for f, _ in samples]), 1),
                lowest_sky_pct=round(100 * worst, 1), lowest_at_s=t)


def classify(skies, az, el):
    # Require agreement over three positions, the neighbouring azimuth bins and a 5 degree buffer.
    n = round(az / STEP)
    mask = skies[:, np.arange(n - 1, n + 2) % skies.shape[1]]
    if el > mask.max() + 5:
        return 'clear'
    if el < mask.min() - 5:
        return 'blocked'
    return 'uncertain'


def compare_sky(terrain, plan, epochs, departure, guard):
    tests = defaultdict(Counter)
    skipped = Counter()
    for e in epochs:
        t = e.t - departure
        if plan.state(t, guard) != SURFACE or not any(sys in e.parts for sys in SYSTEMS):
            continue
        skies = np.array([terrain.skyline(*plan.point(t + dt)) for dt in (-guard, 0, guard)])
        for sys in SYSTEMS:
            if sys not in e.parts:
                continue
            for s in channels(e.parts[sys]).values():
                az, el, cn = s['azimuth_deg'], s['elevation_deg'], s['cn_dbhz']
                if s['prediction_flags'] & 0xd0 not in (0x40, 0xc0) or not (0 <= az <= 360 and 0 < el <= 90 and cn <= 99):
                    skipped[sys] += 1
                    continue
                for label, direction in (('mapped', az), ('rotated_180', az + 180)):
                    state = classify(skies, direction, el)
                    c = tests[f'{sys}:{label}:{state}']
                    c['sv_samples'] += 1
                    c['nonzero'] += cn > 0
                    c['at25'] += cn >= 25
                    c['range_flag'] += bool(s['tracking'] & 1)
    return dict(skipped=skipped, counts=tests)
