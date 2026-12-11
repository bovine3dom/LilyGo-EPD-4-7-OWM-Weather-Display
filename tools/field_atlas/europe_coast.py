#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Prepare detailed ocean geometry for the close European chart. Read the OSMCoastline polygons once on the VM."""
import argparse
import json
from math import floor
from pathlib import Path
import sqlite3
import shapefile
import shapely as sh
from shapely import affinity
from shapely.geometry import shape
from europe_scenery import clip,parts,digest
from europe_names import MACRO
from mapterhorn_grid import LAT0,LON0,MX,MY,EUROPE

def build(sources,out,tolerance=4):
    if tolerance not in (4,24):raise ValueError('shore scale')
    url='https://osmdata.openstreetmap.de/download/water-polygons-split-4326.zip';src=sources/'water-polygons-split-4326/water_polygons.shp';tmp=out.with_suffix('.tmp');tmp.unlink(missing_ok=True);n=0;fragments=0
    with shapefile.Reader(str(src)) as ds,sqlite3.connect(tmp) as db:
        db.execute('pragma journal_mode=off');db.execute('pragma synchronous=off');db.execute('create table water(mx,my,geom blob)')
        for item in ds.iterShapes(bbox=EUROPE):
            v=clip(shape(item.__geo_interface__),EUROPE)
            if v.is_empty:continue
            v=affinity.affine_transform(v,(MX,0,0,MY,-LON0*MX,-LAT0*MY));v=v if v.is_valid else sh.make_valid(v);n+=1
            for g in parts(v,'Polygon'):
                # Preserve detail at the harbour. The distribution's split polygons overlap at their sides.
                g=g.simplify(tolerance,preserve_topology=True);x,y,e,t=(floor(z/MACRO) for z in g.bounds)
                for my in range(y,t+1):
                    for mx in range(x,e+1):
                        b=(mx*MACRO,my*MACRO,(mx+1)*MACRO,(my+1)*MACRO);p=clip(g,b)
                        if not p.is_empty and p.area>0:db.execute('insert into water values(?,?,?)',(mx,my,p.wkb));fragments+=1
        db.execute('create index tile on water(mx,my)')
    tmp.replace(out);return dict(simplify_m=tolerance,url=url,sha256=digest(sources/'water-polygons-split-4326.zip'),source_features=n,macro_parts=fragments,index_sha256=digest(out),license='© OpenStreetMap contributors, ODbL 1.0; OSMCoastline, FOSSGIS e.V.',bounds=EUROPE)
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('sources',type=Path);p.add_argument('index',type=Path);p.add_argument('--metres',type=int,choices=(4,24),default=4);a=p.parse_args();print(json.dumps(build(a.sources,a.index,a.metres)))
