# SPDX-License-Identifier: GPL-3.0-only
"""Coordinates shared by the PMTiles extract and the continent relief builder. X east, Y north."""
import math

LAT0,LON0=47.1,9.0
MX,MY=111320*math.cos(math.radians(LAT0)),111132.0
SIDE=12288
EUROPE=(-25.,34.,48.,72.)


def chart(bounds):
    w,s,e,n=bounds
    if not (-179<=w<e<=179 and -84<=s<n<=84):raise ValueError('Select a bounded WGS84 area')
    return (math.floor((w-LON0)*MX/SIDE),math.floor((s-LAT0)*MY/SIDE),
            math.ceil((e-LON0)*MX/SIDE),math.ceil((n-LAT0)*MY/SIDE))


def source_box(bounds,z):
    if not 0<=z<=12:raise ValueError('Select a planet.pmtiles zoom from 0 to 12')
    x,y,xx,yy=chart(bounds);world=512*(1<<z)
    def px(i):return (LON0+i*SIDE/MX+180)/360*world-.5
    def py(j):return (1-math.asinh(math.tan(math.radians(LAT0+j*SIDE/MY)))/math.pi)*world/2-.5
    # Bilinear sampling uses the two adjacent pixel centres, including the shared outermost vertex.
    return (math.floor(px(x))//512, math.floor(py(yy))//512,
            (math.floor(px(xx))+1)//512, (math.floor(py(y))+1)//512)
