# SPDX-License-Identifier: GPL-3.0-only
"""Local metric grid and data sources for the Zürich HB – Chur pilot."""
import math

LAT0, LON0 = 47.1, 9.0
MX, MY = 111320 * math.cos(math.radians(LAT0)), 111132.0
CELL, SIDE = 32, 64
TILE = CELL * SIDE
# These guide points select coverage. The replay follows connected OSM ways.
GUIDE = [(8.540, 47.378), (8.520, 47.366), (8.563, 47.297), (8.654, 47.230),
         (8.703, 47.203), (8.778, 47.202), (8.855, 47.193), (9.062, 47.134),
         (9.105, 47.121), (9.170, 47.118), (9.255, 47.115), (9.312, 47.120),
         (9.376, 47.061), (9.444, 47.046), (9.531, 47.006), (9.554, 46.968),
         (9.527, 46.853)]
VIA = [('Zürich HB', 0), ('Thalwil', 2), ('Pfäffikon SZ', 5), ('Ziegelbrücke', 7),
       ('Unterterzen', 10), ('Sargans', 13), ('Landquart', 15), ('Chur', 16)]
PBF = 'switzerland-260101.osm.pbf'
BASE = 'https://download.geofabrik.de/europe/switzerland/'
GN = 'https://download.geonames.org/export/dump/CH.zip'
DEM_BASE = 'https://copernicus-dem-30m.s3.eu-central-1.amazonaws.com'
DEMS = [f'Copernicus_DSM_COG_10_N{n}_00_E{e:03d}_00_DEM' for n in (46, 47) for e in (8, 9)]
OSM_CREDIT = '© OpenStreetMap contributors · ODbL 1.0 · https://www.openstreetmap.org/copyright'
GN_CREDIT = 'GeoNames · CC BY 4.0 · https://www.geonames.org/ · https://creativecommons.org/licenses/by/4.0/ · Swiss places selected and projected.'
DEM_CREDIT = 'Relief produced using Copernicus WorldDEM-30 © DLR e.V. 2010-2014 and © Airbus Defence and Space GmbH 2014-2018 provided under COPERNICUS by the European Union and ESA; all rights reserved.'
TUNNEL, SERVICE, LIGHT, NARROW = 1, 2, 4, 8


def xy(lon, lat):
    return round((lon - LON0) * MX), round((lat - LAT0) * MY)


def lonlat(x, y):
    return LON0 + x / MX, LAT0 + y / MY


def segdist(p, a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]
    u = min(1, max(0, ((p[0]-a[0])*dx + (p[1]-a[1])*dy) / (dx*dx + dy*dy)))
    return math.hypot(p[0]-a[0]-u*dx, p[1]-a[1]-u*dy)


def coverage():
    guide = [xy(*p) for p in GUIDE]
    xs, ys = zip(*guide)
    reach = 4500 + TILE / math.sqrt(2)
    return {(i, j) for i in range(math.floor((min(xs)-reach)/TILE), math.ceil((max(xs)+reach)/TILE))
            for j in range(math.floor((min(ys)-reach)/TILE), math.ceil((max(ys)+reach)/TILE))
            if any(segdist(((i+.5)*TILE, (j+.5)*TILE), a, b) <= reach for a,b in zip(guide, guide[1:]))}
