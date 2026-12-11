# SPDX-License-Identifier: GPL-3.0-only
"""Count unique endpoint records in the national extract. No node coordinates needed."""
import argparse
import json
import osmium

def measure(path):
    vertices=set(); edges=set(); ways=0
    for way in osmium.FileProcessor(path,osmium.osm.WAY):
        if way.tags.get('railway') not in ('rail','light_rail','tram','narrow_gauge'): continue
        ways+=1
        prev=None
        for n in way.nodes:
            i=n.ref; vertices.add(i)
            if prev is not None and i!=prev: edges.add((min(i,prev),max(i,prev)))
            prev=i
    return dict(ways=ways,vertices=len(vertices),edges=len(edges),
                current_vertex_plus_edge_bytes=8*len(vertices)+9*len(edges),
                minimum_spatial_ref_bytes=4*len(edges))
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('pbf');print(json.dumps(measure(p.parse_args().pbf),indent=2))
