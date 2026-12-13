#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Join directional OSM speed and usage tags to the original, clipped railway edge stream."""
import argparse
from collections import Counter
import json
from pathlib import Path
import struct
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'field_atlas'))
from rail_spool import EDGE, policy, sha
from line_pace import limits

SPEED = struct.Struct('<HHB')


def directed(edges, ways, describe):
    # The spool is an ordered subsequence of the same PBF. Clipping is by node pair.
    wanted = next(edges, None)
    for way in ways:
        if wanted is None:
            break
        tags = way.tags
        kind = policy(tags)
        if kind is None:
            continue
        value = describe(tags)
        previous = None
        for node in way.nodes:
            a, b = previous, node.ref
            previous = b
            if a is None or a == b or (min(a, b), max(a, b), kind) != (wanted[0], wanted[1], wanted[-1]):
                continue
            yield a, b, value
            wanted = next(edges, None)
            if wanted is None:
                break
    if wanted is not None:
        raise ValueError('incomplete edge join')


def match(edges, ways):
    def describe(tags):
        usage = tags.get('usage', '')
        high = tags.get('highspeed') == 'yes'
        cat = 3 if high else 2 if usage == 'main' else 1 if usage == 'branch' else 4 if usage in (
            'industrial', 'military', 'test') or tags.get('passenger_lines') == '0' else 0
        return (*limits(tags), cat)

    for a, b, (forward, backward, cat) in directed(edges, ways, describe):
        yield (forward, backward, cat) if a < b else (backward, forward, cat)


def build(spool, pbf, output):
    import osmium
    meta = json.loads((spool / 'spool.json').read_text())
    path = spool / 'edges.bin'
    if (meta['format'] != 'osm-rail-spool-v1' or sha(path) != meta['sha256']
            or sha(pbf) != meta['rail_input_sha256'] or meta['missing_allowed']):
        raise ValueError('use a complete railway spool and its original rail PBF')
    if output.exists():
        raise ValueError('choose a new output file')
    def edges(f):
        while buf := f.read(16384 * EDGE.size):
            yield from EDGE.iter_unpack(buf)
    counts = Counter()
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        result = Path(tmp) / 'speeds'
        with path.open('rb') as f, result.open('wb') as out:
            out.write(b'RSP1' + bytes.fromhex(meta['sha256']))
            ways = osmium.FileProcessor(pbf, osmium.osm.WAY)
            for a, b, cat in match(edges(f), ways):
                out.write(SPEED.pack(a, b, cat))
                counts['edges'] += 1
                counts['with_speed'] += int(bool(a or b))
                counts['highspeed'] += int(cat == 3)
        if counts['edges'] != meta['pairs']:
            raise ValueError('spool size differs from manifest')
        result.rename(output)
    return dict(**counts, sha256=sha(output))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('spool', 'pbf', 'output'):
        p.add_argument(name, type=Path)
    args = p.parse_args()
    print(json.dumps(build(args.spool, args.pbf, args.output), indent=2))
