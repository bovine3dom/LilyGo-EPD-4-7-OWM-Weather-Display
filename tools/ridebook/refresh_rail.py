#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Replace the dated rail layers of a complete atlas in a fresh host directory."""
import argparse
import gzip
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'field_atlas'))
import boarding_card
import card
import context_card
import context_inputs
import context_moving
from host_edition import publish
import ride_directory
import route_anchors
import route_fill
import route_pack
from station_hint import ranks


def credits(source, path):
    manifest = json.loads((source/'rail-manifest.json').read_text())
    with path.open('xb') as raw, gzip.GzipFile(filename='', fileobj=raw, mode='wb', mtime=0) as out:
        out.write(('Transitous / MOTIS via https://api.transitous.org/gtfs/data/\n'
                   'Source SHA256SUMS digest: '+manifest['edition']+'\n').encode())
        for name in ('feed_info.txt', 'agency.txt', 'attributions.txt'):
            file = source/name
            if card.digest(file) != manifest['files'][name]['sha256']:
                raise ValueError(f'Check the source of {name}')
            out.write(('\n'+name+'\n').encode())
            with file.open('rb') as src:
                shutil.copyfileobj(src, out)


def refresh(atlas, dataset, rail, speeds, programs, ground, target, weights=None, axes=None):
    root = atlas/'FIELDATLAS'
    generation, slot, previous = card.editions(root)[0]
    layers = dict(previous['layers'])
    if target.exists() or 'rail-sky' not in layers or 'europe-motion' not in layers:
        raise ValueError('Choose a new target and a complete European atlas')
    work = dataset/'refresh'
    work.mkdir()
    report = {}

    def record(step, data):
        report[step] = data
        (work/(step+'.json')).write_text(json.dumps(data, indent=2)+'\n')
        print(step, 'complete', flush=True)

    source, times = dataset/'world-shapes', dataset/'europe.rns2'
    anchors, original = work/'anchors', work/'publisher.rgp'
    record('anchors', route_anchors.build(source, times, anchors))
    record('publisher', route_pack.build(source, dataset/'curves-8m', anchors, original))
    track = card.object_at(root, layers['europe-track']['sha256'])
    spool = rail/'spool'
    routed = work/'routed'
    routed.mkdir()
    record('routing', route_fill.bake(times, original, track, spool, speeds, programs/'route_fill',
                                      routed, short_prior=.8458, station_pbf=rail/'rail.osm.pbf'))
    # Every old run ordinal and station reference is local to the old
    # timetable. Replace this entire group in one verified manifest.
    changes = {'europe-stations': times, 'europe-curves': routed/'curves.rgp'}
    for key, path in changes.items():
        layers[key] = dict(bytes=path.stat().st_size, sha256=card.digest(path))

    def layer(key):
        return changes[key] if key in changes else card.object_at(root, layers[key]['sha256'])

    index, names = work/'index', work/'names'
    record('directory', ride_directory.build(root, dict(layers=layers), index, names, changes))
    keyboard, stats = boarding_card.build(index.read_bytes(), names, ranks(weights))
    (work/'keyboard').write_bytes(keyboard)
    record('keyboard', stats)
    credits(source, work/'credits.gz')
    changes.update({'ride-index': index, 'ride-stops': names, 'ride-keyboard': work/'keyboard',
                    'planet-rail-credits': work/'credits.gz'})

    tables = work/'tables'
    tables.mkdir()
    meta = context_inputs.prepare_tables(generation+1, layers, layer, rail, speeds, axes, tables)
    (tables/'input.json').write_text(json.dumps(meta, indent=2)+'\n')
    edges = spool/'edges.bin'
    for tool, args in [('geometry', [edges, speeds, ground]), ('platforms', [edges]), ('traffic', [])]:
        result = subprocess.check_output([programs/tool, *args], cwd=tables)
        (tables/(tool+'.json')).write_bytes(result)
        print(tool, 'complete', flush=True)

    ids = meta['layers']
    record('context', context_card.encode(tables, meta, ids, work))
    record('moving', context_moving.encode(tables, programs/'motion', work/'motion',
                                           ids['europe-curves'], ids['europe-stations']))
    changes.update({'rail-context': work/'context', 'rail-context-credits': work/'notes',
                    'europe-motion': work/'motion'})
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        ready = Path(tmp)/'ready'
        record('edition', publish(root, previous, slot, generation+1, ready, changes))
        ready.rename(target)
    return report


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('atlas', 'dataset', 'rail', 'speeds', 'programs', 'ground', 'target'):
        p.add_argument(name, type=Path)
    p.add_argument('--weights', type=Path)
    p.add_argument('--axes', type=Path)
    result = refresh(**{k: path.resolve() if path else None for k, path in vars(p.parse_args()).items()})
    print(json.dumps(result, indent=2))
