# SPDX-License-Identifier: GPL-3.0-only
"""Build the Swiss pilot pack from cached public inputs."""
import argparse
import hashlib
import heapq
import itertools
import json
import math
from collections import defaultdict
from pathlib import Path
from zipfile import ZipFile

import numpy as np
import rasterio
from rasterio.transform import Affine
from rasterio.warp import reproject, Resampling
import corridor as c
import pack


def clean_graph(nodes, edges):
    # Collapse sub-metre links only when the source has an actual rail edge.
    parent = list(range(len(nodes)))
    def root(n):
        while n != parent[n]:
            parent[n] = parent[parent[n]]
            n = parent[n]
        return n
    for a,b,_ in edges:
        if nodes[a] == nodes[b]:
            parent[root(b)] = root(a)
    links = {}
    for a,b,f in edges:
        a,b = sorted((root(a),root(b)))
        if a != b:
            links[a,b] = min(f,links.get((a,b),f))
    ids = {v:i for i,v in enumerate(sorted(set(itertools.chain.from_iterable(links))))}
    return [nodes[n] for n in ids], [(ids[a],ids[b],f) for (a,b),f in sorted(links.items())]


def itinerary(nodes, edges, stations):
    adj = defaultdict(list)
    main = set()
    for a,b,f in edges:
        if f & (c.LIGHT | c.NARROW):
            continue
        d = math.dist(nodes[a],nodes[b]) * (8 if f & c.SERVICE else 1)
        adj[a].append((b,d)); adj[b].append((a,d))
        if not (f & c.SERVICE):
            main.update((a,b))
    anchors, targets = [], []
    controls = [(n,c.GUIDE[i]) for n,i in c.VIA]
    controls.insert(1, ('Zimmerberg-Basistunnel', (8.52875,47.33368)))
    tunnel_nodes = {n for a,b,f in edges if f == c.TUNNEL for n in (a,b)}
    for name,location in controls:
        guess = c.xy(*location)
        osm_name = 'Zürich Hauptbahnhof' if name == 'Zürich HB' else name
        matches = [(x,y) for x,y,n in stations if n==osm_name and math.dist(guess,(x,y))<1000]
        point = min(matches, key=lambda p:math.dist(guess,p), default=guess)
        pool = tunnel_nodes if name=='Zimmerberg-Basistunnel' else main
        near = [(math.dist(nodes[n],point),n) for n in pool if math.dist(nodes[n],point)<450]
        if not near:
            raise ValueError(f'no mainline near {name}')
        limit = min(near)[0]+75
        targets.append({n for d,n in near if d <= limit})
        anchors.append([name,*point])
    route = []
    for sources, dest in zip(targets,targets[1:]):
        starts = [route[-1]] if route else sorted(sources)
        cost = dict.fromkeys(starts,0)
        pred = {}
        queue = [(0,n) for n in starts]; heapq.heapify(queue)
        while queue:
            d,a = heapq.heappop(queue)
            if d != cost[a]:
                continue
            if a in dest:
                break
            for b,w in adj[a]:
                if d+w < cost.get(b,math.inf):
                    cost[b] = d+w; pred[b] = a; heapq.heappush(queue,(d+w,b))
        else:
            raise ValueError('no connected mainline for '+anchors[targets.index(dest)][0])
        leg = [a]
        while leg[-1] in pred:
            leg.append(pred[leg[-1]])
        route.extend(reversed(leg[:-1] if route else leg))
    # Remove a turn back into a via-point tolerance circle at a junction.
    through = []
    for n in route:
        if len(through)>1 and n==through[-2]:
            through.pop()
        else:
            through.append(n)
    return anchors,through


def labels(folder, tiles, stations):
    out = [(x,y,0,500000+int(n in dict(c.VIA))*500000,n) for x,y,n in stations]
    with ZipFile(folder/'CH.zip') as z, z.open('CH.txt') as f:
        for row in f:
            fields = row.decode().rstrip('\n').split('\t')
            x,y = c.xy(float(fields[5]),float(fields[4]))
            if (x//c.TILE,y//c.TILE) not in tiles:
                continue
            cls,code = fields[6:8]
            if cls=='P' and not code.startswith(('PPLH','PPLX')):
                kind,rank = 1, min(400000,int(fields[14] or 0))
            elif code=='LK':
                kind,rank = 2, 450000 if fields[1] in ('Walensee','Zürichsee') else 100
            else:
                continue
            out.append((x,y,kind,rank,fields[1]))
        stamp = z.getinfo('CH.txt').date_time[:3]
    table = bytearray(); offsets = {}; entries = bytearray()
    for x,y,k,r,n in sorted(set(out),key=lambda p:(-p[3],p[4],p[0],p[1])):
        if n not in offsets:
            offsets[n] = len(table); table.extend(n.encode()+b'\0')
        entries.extend(pack.LABEL.pack(x,y,k,r,offsets[n]))
    return entries,table,stamp


def relief(folder,tiles):
    # One common grid includes a halo. Gradients use ground metres on both axes.
    xs,ys = zip(*tiles); xmin=min(xs)*c.TILE-2*c.CELL; ymax=(max(ys)+1)*c.TILE+2*c.CELL
    w=(max(xs)-min(xs)+1)*c.SIDE+4; h=(max(ys)-min(ys)+1)*c.SIDE+4
    lon,lat=c.lonlat(xmin,ymax)
    affine=Affine(c.CELL/c.MX,0,lon,0,-c.CELL/c.MY,lat)
    dem=np.full((h,w),np.nan,dtype='float32')
    for tile in c.DEMS:
        with rasterio.open(folder/(tile+'.tif')) as src:
            reproject(rasterio.band(src,1),dem,dst_transform=affine,dst_crs='EPSG:4326',
                      dst_nodata=np.nan,init_dest_nodata=False,resampling=Resampling.bilinear,num_threads=1)
    # Mild low-pass suppresses DEM surface noise in the printed hatching.
    smooth=(4*dem+np.roll(dem,1,0)+np.roll(dem,-1,0)+np.roll(dem,1,1)+np.roll(dem,-1,1))/8
    south,east=np.gradient(smooth,c.CELL)
    # Rows point south: a slope rising south faces the northwest light.
    steepness=east**2+south**2
    light=(.7071+.5*east+.5*south)/np.sqrt(1+steepness)
    classes=np.zeros(dem.shape,dtype='uint8')
    for threshold in (.64,.48,.25):
        classes += light<threshold
    classes=np.maximum(classes,(steepness>.32**2).astype('uint8'))
    index=bytearray(); data=bytearray()
    for tx,ty in sorted(tiles):
        left=(tx*c.TILE-xmin)//c.CELL; top=(ymax-(ty+1)*c.TILE)//c.CELL
        block=classes[top:top+c.SIDE,left:left+c.SIDE]
        if not np.isfinite(dem[top:top+c.SIDE,left:left+c.SIDE]).all():
            raise ValueError(f'incomplete DEM at {tx},{ty}')
        raw=((block[:,::4]<<6)|(block[:,1::4]<<4)|(block[:,2::4]<<2)|block[:,3::4]).tobytes()
        codec,enc=pack.encode_tile(raw)
        index.extend(pack.TIDX.pack(tx,ty,len(data),len(enc),codec)); data.extend(enc)
    return index,data


def shorelines(folder):
    data=bytearray()
    for hole,points in json.loads((folder/'lakes.json').read_text()):
        keep={0,len(points)-1}; stack=[(0,len(points)-1)]
        while stack:
            a,b=stack.pop()
            if b-a<2: continue
            first,last=points[a],points[b]
            distance=(lambda p:math.dist(p,first)) if first==last else (lambda p:c.segdist(p,first,last))
            d,i=max((distance(points[i]),i) for i in range(a+1,b))
            if d>4:
                keep.add(i);stack.extend(((a,i),(i,b)))
        if len(keep)<4: continue
        data.extend(pack.records('<BI',[(hole,len(keep))]));data.extend(pack.records('<ii',(points[i] for i in sorted(keep))))
    return data


def build(folder,out):
    graph=json.loads((folder/'rail-graph.json').read_text())
    nodes,edges=clean_graph(graph['nodes'],graph['edges'])
    anchors,ride=itinerary(nodes,edges,graph['stations'])
    bins=defaultdict(list)
    for i,(a,b,_) in enumerate(edges):
        xa,ya=nodes[a]; xb,yb=nodes[b]
        for x in range(min(xa,xb)//pack.BIN,max(xa,xb)//pack.BIN+1):
            for y in range(min(ya,yb)//pack.BIN,max(ya,yb)//pack.BIN+1):
                bins[x,y].append(i)
    index=bytearray(); refs=bytearray()
    for (x,y),es in sorted(bins.items()):
        index.extend(pack.BINS.pack(x,y,len(refs)//4,len(es)))
        refs.extend(pack.records('<I',((e,) for e in es)))
    tiles=c.coverage(); labs,strings,stamp=labels(folder,tiles,graph['stations']); ti,terrain=relief(folder,tiles)
    inputs=[(c.PBF,c.BASE+c.PBF),('CH.zip',c.GN)]+[(s+'.tif',f'{c.DEM_BASE}/{s}/{s}.tif') for s in c.DEMS]
    sources=[]
    for name,url in inputs:
        with (folder/name).open('rb') as f:
            sources.append({'url':url,'sha256':hashlib.file_digest(f,'sha256').hexdigest()})
    meta={'name':'Zürich HB – Chur','origin_lon_lat':[c.LON0,c.LAT0],'metres_per_degree':[c.MX,c.MY],
          'terrain_cell_m':c.CELL,'terrain_tile_cells':c.SIDE,'edge_bin_m':pack.BIN,'via':anchors,
          'route_m':round(sum(math.dist(nodes[a],nodes[b]) for a,b in zip(ride,ride[1:]))),
          'gn_dump_date':'%04d-%02d-%02d'%stamp,'credits':[c.OSM_CREDIT,c.GN_CREDIT,c.DEM_CREDIT],'sources':sources}
    parts={'META':json.dumps(meta,ensure_ascii=False,separators=(',',':')).encode(),
           'PROJ':pack.records('<dddd',[(c.LON0,c.LAT0,c.MX,c.MY)]),
           'VERT':pack.records('<ii',nodes),'EDGE':pack.records('<IIB',edges),'BINS':index,'EIDS':refs,
           'RIDE':pack.records('<I',((n,) for n in ride)),'LABL':labs,'TEXT':strings,'WATR':shorelines(folder),'TIDX':ti,'TERR':terrain}
    out.parent.mkdir(parents=True,exist_ok=True); pack.write(out,parts)
    print(meta['name'],meta['route_m'],'m;',len(edges),'segments;',len(tiles),'terrain tiles')
    print(out,out.stat().st_size,{k:len(v) for k,v in parts.items()})


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__); p.add_argument('cache',type=Path); p.add_argument('output',type=Path)
    a=p.parse_args(); build(a.cache,a.output)
