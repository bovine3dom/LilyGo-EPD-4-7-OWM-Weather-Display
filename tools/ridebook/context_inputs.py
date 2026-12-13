#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Prepare checked, local tables for the European rail context bake."""
import argparse
import json
from pathlib import Path
import struct
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'field_atlas'))
import card
from rail_spool import EDGE
from route_fill import unpack, stations, curves, FORMATS, TABLES
from route_speeds import directed


def attributes(spool, pbf, speeds, output):
    import osmium
    meta = json.loads((spool / 'spool.json').read_text())
    path = spool / 'edges.bin'
    with speeds.open('rb') as speed:
        if (speed.read(36) != b'RSP1'+bytes.fromhex(meta['sha256']) or
                speeds.stat().st_size != 36+5*meta['pairs'] or
                card.digest(path) != meta['sha256'] or card.digest(pbf) != meta['rail_input_sha256'] or
                meta['missing_allowed'] or path.stat().st_size != meta['pairs']*EDGE.size):
            raise ValueError('Check rail spool, clipped PBF and speed identities')

    numbers = {}
    gauges = {}

    def tags(t):
        label = t.get('railway:track_ref', '')
        ref = numbers.setdefault(label, len(numbers)+1) if label and label[0].isdigit() else 0
        gauge = t.get('gauge') or ('1000' if t['railway'] == 'narrow_gauge' else '1435')
        return struct.pack('<HH', ref, gauges.setdefault(gauge, len(gauges)+1))

    def edges(f):
        while buf := f.read(16384*EDGE.size):
            yield from EDGE.iter_unpack(buf)

    with path.open('rb') as f, output.open('xb') as out:
        ways = osmium.FileProcessor(pbf, osmium.osm.WAY)
        for _, _, row in directed(edges(f), ways, tags):
            out.write(row)
    if output.stat().st_size != 4*meta['pairs']:
        raise ValueError('Incomplete tag stream')
    return meta


def heights(shp, output):
    # Optional measured rail axes. Convert horizontal coordinates only.
    from rasterio.warp import transform
    from rail_heights import axes
    with output.open('xb') as out:
        if shp is None:
            return

        def emit(points):
            x, y = transform('EPSG:2056', 'EPSG:4326', *zip(*((a, b) for a, b, _, _ in points)))
            prev = None
            for u, v, (_, _, z, kind) in zip(x, y, points):
                xy = round(u*1e6), round(v*1e6), round(z*100)
                if kind and prev and 0 < xy[2] < 400000 and 0 < prev[2] < 400000:
                    out.write(struct.pack('<6iI', *prev, *xy, kind))
                prev = xy

        points = []
        for kind, sequence in axes(shp, shp.with_suffix('.dbf')):
            cover = 2 if kind in (b'Tunnel', b'Unterfuehrung', b'Galerie') else 1
            for j, ((x, y), z) in enumerate(sequence):
                points.append((x, y, z, cover if j else 0))
            if len(points) > 50000:
                emit(points)
                points.clear()
        if points:
            emit(points)


def prepare(source, rail, speeds, measured, work):
    root = source/'FIELDATLAS'
    generation, _, previous = card.editions(root)[0]
    layers = previous['layers']
    def layer(key):
        return card.object_at(root, layers[key]['sha256'])
    return prepare_tables(generation, layers, layer, rail, speeds, measured, work)


def prepare_tables(generation, layers, layer, rail, speeds, measured, work):
    h, counts = unpack(layer('europe-stations'), work, b'RNS2', stations.HEAD.size, b'RNP1', (
        (None, 4), ('platforms', 12), (None, 24), (None, 4), (None, 16), ('masks', 1),
        ('runs', 20), ('calls', 20), (None, 1)))
    old, sizes = unpack(layer('europe-curves'), work, b'RGP1', curves.HEAD.size, b'RGD1',
                        list(zip(TABLES, (f.size for f in FORMATS))) + [('ranges', 8), ('limits', 8)])
    off = curves.HEAD.size+7*curves.DESC.size
    first = struct.unpack_from('<I', old, off+4)[0]
    if (h[8:40] != old[8:40] or old[40:72].hex() != layers['europe-stations']['sha256'] or
            old[off:off+4] != b'OSM1' or old[off+40:off+72].hex() != layers['europe-track']['sha256'] or
            old[off+72:off+104].hex() != card.digest(speeds) or old[off+112:off+116] != b'VIA1' or
            first+sizes[5] != sizes[3]):
        raise ValueError('Check route, timetable and map identities')
    meta = attributes(rail/'spool', rail/'rail.osm.pbf', speeds, work/'attributes')
    with layer('europe-track').open('rb') as f:
        if f.read(164)[132:].hex() != meta['rail_input_sha256']:
            raise ValueError('Check track layer and PBF')
    heights(measured, work/'axes')
    nd, _, _, masks = stations.HEAD.unpack_from(h)[-4:]
    if nd*((masks+7)//8) != counts[5]:
        raise ValueError('Calendar dimensions')
    (work/'dimensions').write_text(f'{first} {nd} {masks}\n')
    return dict(generation=generation, layers={k: v['sha256'] for k, v in layers.items()},
                stations=counts, geometry=sizes, publisher_shapes=first, days=nd, calendars=masks,
                spool=meta['sha256'], measured_segments=(work/'axes').stat().st_size//28)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'rail', 'speeds', 'destination'):
        p.add_argument(name, type=Path)
    p.add_argument('--rail-axes', type=Path, help='swissTLM3D PolyLineZ in EPSG:2056, LN02')
    args = p.parse_args()
    if args.destination.exists():
        p.error('Choose an unused directory')
    with tempfile.TemporaryDirectory(dir=args.destination.parent) as tmp:
        work = Path(tmp)/'tables'
        work.mkdir()
        result = prepare(args.source, args.rail, args.speeds, args.rail_axes, work)
        (work/'input.json').write_text(json.dumps(result, indent=2)+'\n')
        work.rename(args.destination)
    print(json.dumps({k: v for k, v in result.items() if k != 'layers'}, indent=2))
