# SPDX-License-Identifier: GPL-3.0-only
"""Extract the rail graph once. Retain OSM node identity at crossings."""
import argparse
import json
from pathlib import Path
import osmium
from corridor import PBF, SERVICE, LIGHT, NARROW, TUNNEL, TILE, coverage, xy


def extract(folder):
    tiles = coverage()
    nodes, edges, stations = {}, {}, []
    src = osmium.FileProcessor(folder/PBF).with_locations('sparse_mem_array')
    for o in src.with_filter(osmium.filter.KeyFilter('railway')):
        kind = o.tags.get('railway')
        if o.is_node() and kind in ('station', 'halt') and o.tags.get('name'):
            x, y = xy(o.location.lon, o.location.lat)
            if (x//TILE, y//TILE) in tiles and o.tags.get('station') not in ('tram', 'subway'):
                stations.append([x, y, o.tags['name']])
        if not o.is_way() or kind not in ('rail', 'light_rail', 'tram', 'narrow_gauge'):
            continue
        flags = ((TUNNEL if o.tags.get('tunnel', 'no') != 'no' else 0) |
                 (SERVICE if o.tags.get('service') else 0) |
                 (LIGHT if kind in ('tram', 'light_rail') else 0) |
                 (NARROW if kind == 'narrow_gauge' or o.tags.get('gauge') == '1000' else 0))
        prev = None
        for pt in o.nodes:
            if not pt.location.valid():
                prev = None
                continue
            x, y = xy(pt.lon, pt.lat)
            if (x//TILE, y//TILE) not in tiles:
                prev = None
                continue
            nid = pt.ref
            nodes[nid] = (x, y)
            if prev is not None and nid != prev:
                key = (min(prev, nid), max(prev, nid))
                edges[key] = min(flags, edges.get(key, flags))
            prev = nid
    ids = {n: i for i, n in enumerate(sorted(nodes))}
    result = {'nodes': [nodes[n] for n in ids], 'edges': [(ids[a], ids[b], f) for (a,b),f in sorted(edges.items())],
              'stations': sorted(stations)}
    tmp = folder/'rail-graph.tmp'
    tmp.write_text(json.dumps(result, separators=(',', ':'), ensure_ascii=False))
    tmp.replace(folder/'rail-graph.json')
    print(len(nodes), 'vertices,', len(edges), 'rail segments,', len(stations), 'stations')


def lakes(folder):
    # Let libosmium assemble relation members and islands before simplification.
    selected = coverage()
    names = [('name',n) for n in ('Zürichsee','Obersee','Walensee')]
    proc = osmium.FileProcessor(folder/PBF).with_locations('sparse_mem_array').with_areas(osmium.filter.TagFilter(*names))
    proc = proc.with_filter(osmium.filter.EntityFilter(osmium.osm.AREA)).with_filter(osmium.filter.TagFilter(*names))
    rings = []
    for area in proc:
        if area.tags.get('natural')!='water' and area.tags.get('water')!='lake':
            continue
        for outer in area.outer_rings():
            points = [xy(n.lon,n.lat) for n in outer]
            # Several Swiss lakes have the name Obersee.
            if not any((x//TILE,y//TILE) in selected for x,y in points):
                continue
            rings.append([0,points]); rings.extend([1,[xy(n.lon,n.lat) for n in ring]] for ring in area.inner_rings(outer))
    if not rings:
        raise ValueError('missing lake polygons')
    (folder/'lakes.json').write_text(json.dumps(rings,separators=(',',':')))
    print(len(rings),'shorelines and islands')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('cache', type=Path); p.add_argument('--water-only',action='store_true')
    args = p.parse_args()
    if not args.water_only:
        extract(args.cache)
    lakes(args.cache)
