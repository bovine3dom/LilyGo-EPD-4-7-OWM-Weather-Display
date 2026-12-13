# SPDX-License-Identifier: GPL-3.0-only
"""Add optional OSM station tracks to the router's private graph."""
from collections import defaultdict
import math
from pathlib import Path
import shutil
import struct
import tempfile

from rail_spool import EDGE, policy
from route_speeds import SPEED
from line_pace import limits

PLATFORM = struct.Struct('<iiI')
SIDING = 64


def connections(platforms, ways):
    # Index a superset of the 450 m search circle. The router checks
    # distance to the specific endpoints and exact OSM node continuity.
    grid = defaultdict(set)
    for y, x, _ in platforms:
        dx = math.ceil(406/math.cos(math.radians(y*1e-5)))
        for j in range((y-406)//500, (y+406)//500+1):
            for i in range((x-dx)//500, (x+dx)//500+1):
                grid[j].add(i)
    for way in ways:
        tags = dict(way.tags)
        if (tags.pop('service', '') != 'siding' or tags.get('passenger_lines') == '0' or
                tags.get('usage') in ('industrial', 'military', 'test')):
            continue
        kind = policy(tags)
        if kind is None:
            continue
        fwd, back = limits(tags)
        before = None
        for node in way.nodes:
            if not node.location.valid():
                raise ValueError(f'Incomplete station track {way.id}')
            k = node.ref
            x, y = (node.location.x+50)//100, (node.location.y+50)//100
            if x//500 not in grid.get(y//500, ()):
                before = None
                continue
            if before:
                j, u, v = before
                if j < k:
                    yield EDGE.pack(j, k, u, v, x, y, kind | SIDING), SPEED.pack(fwd, back, 0)
                elif k < j:
                    yield EDGE.pack(k, j, x, y, u, v, kind | SIDING), SPEED.pack(back, fwd, 0)
            before = k, x, y


def extend(work, pbf, original, speeds):
    import osmium
    edge_file, speed_file = work/'routing.edges', work/'routing.speeds'
    shutil.copyfile(original, edge_file)
    shutil.copyfile(speeds, speed_file)
    count = 0
    with tempfile.TemporaryDirectory(dir=work) as tmp:
        source = osmium.FileProcessor(pbf, osmium.osm.NODE | osmium.osm.WAY)
        ways = (source.with_locations('sparse_file_array,'+str(Path(tmp)/'nodes'))
                .with_filter(osmium.filter.EntityFilter(osmium.osm.WAY))
                .with_filter(osmium.filter.TagFilter(('service', 'siding'))))
        platforms = PLATFORM.iter_unpack((work/'platforms').read_bytes())
        with edge_file.open('ab') as graph, speed_file.open('ab') as tags:
            for edge, pace in connections(platforms, ways):
                graph.write(edge)
                tags.write(pace)
                count += 1
    return edge_file, speed_file, count
