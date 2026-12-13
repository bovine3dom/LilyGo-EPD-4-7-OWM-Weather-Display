#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Publish spatial passage indexes for an offline start between stations."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'field_atlas'))
import card
from host_edition import publish
from context_regional import FEEDS
from route_pack import pages


def encode(work, indexer, obj, curves, times):
    status = work/'motion.json'
    if not status.exists():
        status.write_bytes(subprocess.check_output([indexer.resolve()], cwd=work))
    meta = json.loads(status.read_text())
    tables = []
    for name, size in (('grid', 8), ('pieces', 20), ('local', 8), ('passes', 16)):
        path = work/name
        if path.stat().st_size != meta[name]*size:
            raise ValueError('Incomplete table '+name)
        tables.append((struct.Struct(f'{size}s'), path))
    pages(obj, curves, times, 0, meta['step'], 0, tables,
          struct.pack('<4i', *meta['bounds']), magic=b'MVI1', data=b'MVP1')
    return dict(**meta, bytes=obj.stat().st_size)


def stage(source, base, regional, indexer, target):
    root = source/'FIELDATLAS'
    generation, slot, previous = card.editions(root)[0]
    layers = {k: v['sha256'] for k, v in previous['layers'].items()}
    report, changes = {}, {}
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        tmp = Path(tmp)
        for feed in ('europe', *FEEDS):
            times = 'europe-stations' if feed == 'europe' else feed+'-times'
            if times not in layers:
                continue
            curves = feed+'-curves'
            if feed == 'europe':
                work = base
                before = json.loads((work/'input.json').read_text())['layers']
                checked = before[times], before[curves]
            else:
                work = regional/feed
                before = json.loads((work/'routing.json').read_text())
                checked = before['times'], before['routes']
            if checked != (layers[times], layers[curves]):
                raise ValueError(f'Check original curve and station inputs for {feed}')
            obj = tmp/feed
            report[feed] = encode(work, indexer, obj, layers[curves], layers[times])
            changes[feed+'-motion'] = obj
        ready = tmp/'ready'
        report.update(publish(root, previous, slot, generation+1, ready, changes))
        ready.rename(target)
    return report


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'base', 'regional', 'indexer', 'target'):
        p.add_argument(name, type=Path)
    print(json.dumps(stage(**vars(p.parse_args())), indent=2))
