# SPDX-License-Identifier: GPL-3.0-only
"""Select active Swiss railways, stations and halts with their original node references."""
import argparse
from pathlib import Path
import osmium

RAIL = ('rail', 'light_rail', 'narrow_gauge', 'tram')


def extract(source, output, rail=RAIL):
    output.parent.mkdir(parents=True, exist_ok=True)
    tmp = output.with_suffix('.tmp.osm.pbf')
    with osmium.BackReferenceWriter(tmp, source, overwrite=True) as dst:
        src = osmium.FileProcessor(source, osmium.osm.NODE | osmium.osm.WAY)
        for obj in src.with_filter(osmium.filter.KeyFilter('railway')):
            kind = obj.tags.get('railway')
            if (obj.is_way() and kind in rail) or (obj.is_node() and kind in ('station', 'halt')):
                dst.add(obj)
    tmp.replace(output)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('source', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('--subway', action='store_true', help='also retain mapped metro tracks')
    a = p.parse_args()
    extract(a.source, a.output, RAIL+('subway',) if a.subway else RAIL)
