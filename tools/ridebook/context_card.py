#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Stage rail profiles, station alternatives, opposing traffic and horizon angles."""
import argparse
import json
from pathlib import Path
import struct
import sys
import tempfile
from zlib import crc32

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'field_atlas'))
import card
from host_edition import publish
from route_pack import pages


def join(work, path, n):
    # One page usually covers all the calls in a journey window.
    index = np.memmap(work/'track-index', dtype='<u4', mode='r')
    loads = np.memmap(work/'traffic', dtype='u1', mode='r').reshape(-1, 8)
    if len(index) != n or len(loads) != n or index.max() >= (work/'tracks').stat().st_size:
        raise ValueError('Check call metadata')
    with path.open('xb') as f:
        for i in range(0, n, 65536):
            offsets = index[i:i+65536].view('u1').reshape(-1, 4)
            np.concatenate((offsets, loads[i:i+65536]), axis=1).tofile(f)


def encode(tables, meta, ids, tmp):
    report = {name: json.loads((tables/(name+'.json')).read_text())
              for name in ('geometry', 'platforms', 'traffic')}
    if (report['geometry']['shapes'] != meta['geometry'][3] or
            (tables/'profile').stat().st_size != meta['geometry'][3]*16 or
            (tables/'cover').stat().st_size != report['geometry']['spans']*8 or
            (tables/'elevations').stat().st_size != report['geometry']['samples']*2 or
            (tables/'tracks').stat().st_size != report['platforms']['track_bytes']):
        raise ValueError('Incomplete context tables')
    join(tables, tmp/'observations', meta['stations'][7])
    paths = (tables/'profile', tables/'elevations', tables/'cover', tmp/'observations', tables/'tracks')
    data = [(struct.Struct(f'{size}s'), path) for size, path in zip((16, 2, 8, 12, 1), paths)]
    report['pages_bytes'] = pages(tmp/'context', ids['europe-curves'], ids['europe-stations'],
                                 0, 12800, meta['publisher_shapes'], data, magic=b'RCX1', data=b'RXD1')
    note = tmp/'notes'
    note.write_text('Railway geometry, posted speeds, tunnels and platform rails: '
                    '© OpenStreetMap contributors (ODbL), https://www.openstreetmap.org/copyright\n'
                    'Timetable: see the timetable notices for this edition. '
                    'Opposing traffic is a model of scheduled occupation.\n'
                    'Ground heights and satellite horizons: see the Mapterhorn notices for this edition.\n'
                    + ('Swiss rail heights: © swisstopo, swissTLM3D. Selected, projected and sampled. '
                       'https://www.swisstopo.admin.ch/en/terms-of-use-free-geodata-and-geoservices\n'
                       if meta['measured_segments'] else ''))
    return report


def stage(source, tables, skyline, target):
    root = source/'FIELDATLAS'
    generation, slot, previous = card.editions(root)[0]
    meta = json.loads((tables/'input.json').read_text())
    ids = {k: layer['sha256'] for k, layer in previous['layers'].items()}
    if generation != meta['generation'] or ids != meta['layers'] or target.exists():
        raise ValueError('Check source edition and choose a fresh target')
    with skyline.open('rb') as sky:
        h = sky.read(512)
        if (len(h) != 512 or h[:4] != b'SKY1' or crc32(h[:508]) != int.from_bytes(h[508:], 'little') or
                int.from_bytes(h[4:8], 'little') != skyline.stat().st_size):
            raise ValueError('Invalid skyline')
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        tmp = Path(tmp)
        report = encode(tables, meta, ids, tmp)
        note = tmp/'notes'
        changes = {'rail-context': tmp/'context', 'rail-sky': skyline, 'rail-context-credits': note}
        report.update(publish(root, previous, slot, generation+1, tmp/'ready', changes))
        report['layers'] = {name: card.digest(path) for name, path in changes.items()}
        (tmp/'ready').rename(target)
    return report


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'tables', 'skyline', 'target'):
        p.add_argument(name, type=Path)
    print(json.dumps(stage(**vars(p.parse_args())), indent=2))
