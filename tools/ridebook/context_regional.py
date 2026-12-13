#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Route the civil-clock supplements on the same OSM network as the dated table."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'field_atlas'))
import card
from host_edition import publish
from context_card import join
from route_fill import unpack, stations, curves, TABLES, FORMATS, ROUTING

FEEDS = ('great-britain', 'irish-rail', 'northern-ireland', 'trenitalia')


def route(root, layers, base, spool, speeds, router, out, feed):
    key = feed+'-times'
    times = card.object_at(root, layers[key])
    with times.open('rb') as f:
        magic = f.read(4)
    if magic not in (b'RNC1', b'RNC2'):
        raise ValueError(f'Check civil station clock for {key}')
    out.mkdir()
    h, ns = unpack(times, out, magic, stations.HEAD.size, b'RNP1', (
        (None, 4), ('platforms', 12), (None, 24), (None, 4), (None, 16), ('masks', 1),
        ('runs', 20), ('calls', 20), (None, 1)))
    nd, _, _, masks = stations.HEAD.unpack_from(h)[-4:]
    stride = (masks+7)//8
    if not nd or (nd+84)*stride != ns[5]:
        raise ValueError('Check supplementary calendars')
    # The final 84 rows describe repetition, not service dates.
    with (out/'masks').open('rb+') as f:
        f.truncate(nd*stride)
    (out/'dimensions').write_text(f'0 {nd} {masks}\n')
    runs = np.memmap(out/'runs', mode='r', dtype='<u4').reshape(-1, 5)
    ordered = runs[:, 0].astype('u8')*65536 + (runs[:, 3] & 65535)
    if not (ordered[1:] >= ordered[:-1]+(runs[:-1, 3] >> 16)).all():
        raise ValueError('Check vehicle order in supplemental station rows')
    for name in ('original', 'marks', 'patterns'):
        (out/name).touch()
    for name in ('attributes', 'axes'):
        (out/name).hardlink_to(base/name)
    edges = spool/'edges.bin'
    pairs = json.loads((spool/'spool.json').read_text())['pairs']
    result = json.loads(subprocess.check_output([router, edges, speeds, str(ns[2]), str(pairs)], cwd=out))
    total = ns[7]-ns[6]
    if sum(result[k] for k in ('qualified_source','routed','no_snap','disconnected','no_path',
                               'detour','budget','implausible')) != total:
        raise ValueError('Incomplete regional leg accounting')
    info = ROUTING.pack(b'OSM1', 0, bytes(32), bytes.fromhex(layers['europe-track']),
                        bytes.fromhex(card.digest(speeds))) + struct.pack('<4sI4s', b'ALT1', 6000, b'VIA1')
    tables = list(zip(FORMATS, (out/k for k in TABLES)))
    tables.extend([(struct.Struct('<II'), out/'ranges'), (struct.Struct('<IHBB'), out/'limits')])
    curves.pages(out/'routes', h[8:40].hex(), layers[key], 8, 450, 1500, tables, info)
    result.update(legs=total, stations=ns, times=layers[key], track=layers['europe-track'],
                  routes=card.digest(out/'routes'))
    (out/'routing.json').write_text(json.dumps(result, indent=2)+'\n')
    print(feed, result['routed'], '/', total, flush=True)


def context(work, layers, data):
    routing = json.loads((work/'routing.json').read_text())
    if (routing['track'] != layers['europe-track'] or routing['times'] != layers[work.name+'-times'] or
            routing['routes'] != card.digest(work/'routes') or
            (work/'profile').stat().st_size != routing['routed_shapes']*16):
        raise ValueError('Check identity of the regional layers')
    join(work, data, routing['stations'][7])
    files = (work/'profile', work/'elevations', work/'cover', data, work/'tracks')
    tables = [(struct.Struct(f'{size}s'), path) for size, path in zip((16, 2, 8, 12, 1), files)]
    curves.pages(work/'context', routing['routes'], routing['times'], 0, 12800, 0,
                 tables, magic=b'RCX1', data=b'RXD1')
    return {k: routing[k] for k in ('legs', 'routed', 'window_breaks', 'paired_legs', 'routed_shapes')}


def stage(source, base, spool, speeds, work, tools, target):
    root = source/'FIELDATLAS'
    generation, slot, previous = card.editions(root)[0]
    layers = {k: r['sha256'] for k, r in previous['layers'].items()}
    old = json.loads((base/'input.json').read_text())
    if (any(layers.get(k) != v for k, v in old['layers'].items()) or
            card.digest(spool/'edges.bin') != old['spool'] or
            not layers.get('rail-context') or target.exists()):
        raise ValueError('Check the host edition, route tables and rail graph')
    ref = card.object_at(root, layers['europe-curves'])
    with ref.open('rb') as f:
        if f.read(4096)[168+72:168+104].hex() != card.digest(speeds):
            raise ValueError('Use the same speed inputs as the dated table')
    work.mkdir(exist_ok=True)
    jobs = [work/f for f in FEEDS if f+'-times' in layers]
    for folder in jobs:
        if not (folder/'routing.json').exists():
            route(root, layers, base, spool, speeds, tools/'route_fill', folder, folder.name)
    for program, args in [('platforms', []), ('geometry', [speeds, base.parent/'ground.sgr'])]:
        if all((d/(program+'.json')).exists() for d in jobs):
            continue
        reports = subprocess.check_output([tools/program, spool/'edges.bin', *args, *jobs[1:]],
                                          cwd=jobs[0], text=True).splitlines()
        for folder, report in zip(jobs, reports, strict=True):
            (folder/(program+'.json')).write_text(report+'\n')
    changes, report = {}, {}
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        tmp = Path(tmp)
        for folder in jobs:
            timing = folder/'traffic.json'
            if not timing.exists():
                timing.write_bytes(subprocess.check_output([tools/'traffic'], cwd=folder))
            feed = folder.name
            report[feed] = context(folder, layers, tmp/feed)
            report[feed].update({k: json.loads((folder/(k+'.json')).read_text())
                                 for k in ('geometry', 'platforms', 'traffic')})
            changes[feed+'-curves'] = folder/'routes'
            changes[feed+'-context'] = folder/'context'
        report.update(publish(root, previous, slot, generation+1, tmp/'ready', changes))
        (tmp/'ready').rename(target)
    return report


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'base', 'spool', 'speeds', 'work', 'tools', 'target'):
        p.add_argument(name, type=Path)
    result = stage(**{k: path.resolve() for k, path in vars(p.parse_args()).items()})
    print(json.dumps(result, indent=2))
