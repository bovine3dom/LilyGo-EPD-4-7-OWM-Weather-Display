#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Bake the offline station keyboard from the same station IDs as the reader."""
import argparse
import json
from pathlib import Path
import struct
import sys
import tempfile
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'field_atlas'))
import card
from host_edition import publish
from station_order import keyboard


def build(index, stops, times):
    raw, stats = keyboard(index, stops, times)
    packed = struct.pack('<I', len(raw)) + zlib.compress(raw, 9)
    if len(raw) > 2*1024*1024 or len(packed) > 1024*1024:
        raise ValueError('Keyboard exceeds the badge budget')
    return packed, dict(stats, packed=len(packed))


def stage(source, generation, target):
    root = source / 'FIELDATLAS'
    old = card.editions(root)
    if not old or old[0][0] != generation or target.exists():
        raise ValueError('Check the input generation and choose a fresh output directory')
    _, slot, previous = old[0]
    def layer(key):
        return card.object_at(root, previous['layers'][key]['sha256'])
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        work = Path(tmp)
        data, stats = build(layer('ride-index').read_bytes(), layer('ride-stops'), layer)
        names = work / 'keyboard'
        names.write_bytes(data)
        ready = work / 'ready'
        stats.update(publish(root, previous, slot, generation+1, ready, {'ride-keyboard': names}))
        ready.rename(target)
    return stats


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('source', type=Path)
    p.add_argument('target', type=Path)
    p.add_argument('--generation', type=int, required=True)
    a = p.parse_args()
    print(json.dumps(stage(a.source, a.generation, a.target), indent=2))
