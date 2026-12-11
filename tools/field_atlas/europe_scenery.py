#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build indexed scenery for the European card on the VM. Natural Earth 5.1.2 and GeoNames."""
import argparse
from collections import Counter,defaultdict
import hashlib
import json
import math
from pathlib import Path
import sqlite3
import struct
import zlib
import shapely as sh
from shapely import affinity
from shapely.geometry import shape, box
from europe_names import MACRO
from mapterhorn_grid import LAT0,LON0,MX,MY,EUROPE

STEP=(16384,65536,MACRO); Q=(1,4,16); HEAD=struct.Struct('<hhHHI'); REC=struct.Struct('<HHBBhB'); POINT=struct.Struct('<HH'); EXT=16384
SETS=('ocean','lakes','lakes_europe','rivers_lake_centerlines','rivers_europe'); NE='https://raw.githubusercontent.com/nvkelso/natural-earth-vector/v5.1.2/geojson/'
def digest(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()

def parts(g,kind):
    if g.is_empty:return
    if g.geom_type==kind:yield g
    elif hasattr(g,'geoms'):
        for p in g.geoms:yield from parts(p,kind)

def clip(g,b):
    x,y,e,n=g.bounds
    if x>=b[0] and y>=b[1] and e<=b[2] and n<=b[3]:return g
    return sh.clip_by_rect(g,*b)

def layers(src,bounds):
    result=[[],[],[]];source={}
    for key in SETS:
        file=src/('ne_10m_'+key+'.geojson');source[key]={'url':NE+file.name,'sha256':digest(file)};river=key.startswith('river')
        for f in json.loads(file.read_bytes())['features']:
            if river and 'river' not in f['properties'].get('featurecla','').lower():continue
            g=clip(shape(f['geometry']),bounds)
            if g.is_empty:continue
            g=affinity.affine_transform(g,(MX,0,0,MY,-LON0*MX,-LAT0*MY));target='LineString' if river else 'Polygon'
            for v in parts(g,target):
                if not v.is_valid:v=sh.make_valid(v)
                result[2 if river else int(key!='ocean')].extend(parts(v,target))
    return result,source

def thin(rows,level):
    # Use population for settlements and height for summits. No minimum summit height at any level.
    if not level:return rows
    buckets=defaultdict(list);cell=(3072,12288)[level-1];quota=(3,5,3,2) if level==1 else (1,3,2,1)
    for x,y,k,r,s,name in rows:
        if level==2 and (k==0 or (k==1 and r<163)):continue
        buckets[x//cell,y//cell,k].append((s,r,name,x,y))
    return [(x,y,k,r,s,n) for (_,_,k),v in buckets.items() for s,r,n,x,y in sorted(v,key=lambda a:(-a[0],-a[1],a[2],a[3],a[4]))[:quota[k]]]

def build(src,namedb,dst,bounds=EUROPE,coast=None,regional=None):
    dst.parent.mkdir(parents=True,exist_ok=True);rect=((bounds[0]-LON0)*MX,(bounds[1]-LAT0)*MY,(bounds[2]-LON0)*MX,(bounds[3]-LAT0)*MY)
    data,source=layers(src,bounds);grids=[];pages=1;trees=[]
    oceans=[]
    for key,index,tol in [('osm-ocean',coast,4),('regional-ocean',regional,24)]:
        if index is None:continue
        ident=json.loads(index.with_suffix('.json').read_bytes())
        if list(bounds)!=ident['bounds'] or ident['source_features']<1 or ident.get('simplify_m',4)!=tol or digest(index)!=ident['index_sha256']:raise ValueError('Detailed coast identity')
        if key=='regional-ocean' and (not coast or ident['sha256']!=source['osm-ocean']['sha256']):raise ValueError('Regional shore source differs')
        source[key]=ident;oceans.append(sqlite3.connect(f'{index.resolve().as_uri()}?mode=ro',uri=True))
    for lev,d in enumerate(STEP):
        x,y=math.floor(rect[0]/d),math.floor(rect[1]/d);nx=math.ceil(rect[2]/d)-x;ny=math.ceil(rect[3]/d)-y;grids.append((x,y,nx,ny,pages));pages+=(nx*ny+40)//41
        # Simplify the source before cutting tiles. Shared sides then have identical crossings.
        sims=[[g.simplify((12,60,220)[lev],preserve_topology=True) for g in v] for v in (([] if oceans and lev<2 else data[0])+data[1],data[2])];trees.append([(a,sh.STRtree(a)) for a in sims])
    directory=bytearray(pages*512);stats=Counter();tmp=dst.with_suffix('.tmp');db=sqlite3.connect(f'{namedb.resolve().as_uri()}?mode=ro',uri=True)
    with tmp.open('wb+') as out:
        out.write(directory);x0,y0,nx,ny,_=grids[2]
        for my in range(y0,y0+ny):
            for mx in range(x0,x0+nx):
                bounds_m=(mx*MACRO,my*MACRO,(mx+1)*MACRO,(my+1)*MACRO);whole=box(*bounds_m)
                labels=list(db.execute('select x,y,k,r,s,name from names where mx=? and my=?',(mx,my)))
                ocean_parts=[[sh.from_wkb(r[0]) for r in db_coast.execute('select geom from water where mx=? and my=?',(mx,my))] for db_coast in oceans]
                for level,d in enumerate(STEP):
                    names=defaultdict(list)
                    for row in thin(labels,level):names[row[0]//d,row[1]//d].append(row)
                    subsets=[]
                    for group,(shapes,tree) in enumerate(trees[level]):
                        vv=[v if v.is_valid else sh.make_valid(v) for v in ocean_parts[min(level,len(oceans)-1)]] if group==0 and level<2 and oceans else []
                        for ix in tree.query(whole):
                            g=clip(shapes[ix],bounds_m)
                            if not g.is_empty:vv.append(g if group or g.is_valid else sh.make_valid(g))
                        # Merge main and supplementary lakes. Preserve islands and remove duplicate shores.
                        geom=sh.union_all(vv) if vv else None
                        if geom is None or geom.is_empty:subsets.append(None)
                        else:sh.prepare(geom);subsets.append(geom)
                    x0l,y0l,nxl,nyl,first=grids[level];q=Q[level]
                    for ty in range(max(y0l,my*MACRO//d),min(y0l+nyl,(my+1)*MACRO//d)):
                        for tx in range(max(x0l,mx*MACRO//d),min(x0l+nxl,(mx+1)*MACRO//d)):
                            names_here=names.get((tx,ty),());x=tx*d;y=ty*d;b=(x,y,x+d,y+d);tile=box(*b);water,river=subsets
                            full=water is not None and water.covers(tile);geom=bytearray();paths=0
                            def path(coords,kind):
                                nonlocal paths
                                pts=[]
                                for east,north in coords:
                                    pt=(max(0,min(EXT,round((east-x)/q))),max(0,min(EXT,round((north-y)/q))))
                                    if not pts or pt!=pts[-1]:pts.append(pt)
                                if len(pts)<(2 if kind else 4):return
                                geom.extend(struct.pack('<BH',kind,len(pts)));paths+=1
                                for pt in pts:geom.extend(POINT.pack(*pt))
                            if not full and water is not None and water.intersects(tile):
                                for poly in parts(clip(water,b),'Polygon'):
                                    path(poly.exterior.coords,0)
                                    for ring in poly.interiors:path(ring.coords,0)
                            if river is not None and river.intersects(tile):
                                for line in parts(clip(river,b),'LineString'):path(line.coords,1)
                            ix=(ty-y0l)*nxl+tx-x0l;at=512*(first+ix//41)+12+12*(ix%41)
                            if not paths and not names_here:
                                if full:struct.pack_into('<III',directory,at,0,0,1);stats['solid_water_tiles']+=1
                                continue
                            payload=bytearray(struct.pack('<HHB',paths,len(names_here),full));payload.extend(geom)
                            for east,north,k,r,s,name in sorted(names_here,key=lambda a:(a[2],-a[4],a[5],a[0],a[1])):
                                payload.extend(REC.pack(min(EXT-1,round((east-x)/q)),min(EXT-1,round((north-y)/q)),k,r,s,len(name)));payload.extend(name)
                            if len(payload)>512*1024:raise ValueError(f'Scenery level {level} tile {tx},{ty}: {len(payload)} bytes; limit 524288')
                            struct.pack_into('<III',directory,at,out.tell(),len(payload),zlib.crc32(payload));out.write(payload)
                            stats['max_tile']=max(stats['max_tile'],len(payload));stats[f'tiles_{level}']+=1;stats[f'labels_{level}']+=len(names_here);stats[f'paths_{level}']+=paths
        size=out.tell();struct.pack_into('<4sHHIII',directory,0,b'ESC1',1,3,size,512*pages,0x43484731)
        for i,g in enumerate(grids):HEAD.pack_into(directory,20+12*i,*g)
        tag=zlib.crc32(directory[:508]);struct.pack_into('<I',directory,508,tag)
        for p in range(1,pages):
            at=512*p;struct.pack_into('<4sII',directory,at,b'ESI2',p,tag);struct.pack_into('<I',directory,at+508,zlib.crc32(directory[at:at+508]))
        out.seek(0);out.write(directory)
    db.close();
    for db_coast in oceans:db_coast.close()
    tmp.replace(dst);return dict(format='ESC1',bytes=size,sha256=digest(dst),bounds=bounds,stats=stats,sources=source)

if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__);a.add_argument('sources',type=Path);a.add_argument('index',type=Path);a.add_argument('output',type=Path);a.add_argument('--osm-coast',type=Path,help='Detailed close and regional ocean index');a.add_argument('--regional-coast',type=Path,help='24-m regional simplification of the same OSM ocean');args=a.parse_args();print(json.dumps(build(args.sources,args.index,args.output,coast=args.osm_coast,regional=args.regional_coast)))
