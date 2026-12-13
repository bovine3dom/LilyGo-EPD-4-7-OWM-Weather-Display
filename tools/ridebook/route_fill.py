#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Fill absent and low-quality stop pairs in a local RGP1 file with OSM paths."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
from zlib import crc32

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'field_atlas'))
import card
import nearby_pack as stations
import route_pack as curves
from rail_spool import EDGE

TABLES = ('sections', 'patterns', 'marks', 'shapes', 'vertices')
FORMATS = (curves.SECTION, curves.PATTERN, curves.MARK, curves.SHAPE, curves.VERT)
ROUTING = struct.Struct('<4sI32s32s32s')


def unpack(path, work, magic, base, tag, specs):
    """Check page addresses, sizes, headers and CRCs before the host router sees the tables."""
    with path.open('rb') as src:
        head = src.read(4096)
        seed = crc32(head[:-4])
        if (len(head) != 4096 or head[:4] != magic or int.from_bytes(head[6:8], 'little') != len(specs)
                or seed != curves.U.unpack_from(head, 4092)[0]):
            raise ValueError('invalid table header')
        page = 1
        counts = []
        for i, (name, width) in enumerate(specs):
            first, count, size, cap = curves.DESC.unpack_from(head, base+12*i)
            if first != page or size != width or cap != 4080//width:
                raise ValueError('invalid page directory')
            counts.append(count)
            n = (count+cap-1)//cap
            if name is None:
                page += n
                src.seek(page*4096)
                continue
            with (work/name).open('xb') as f:
                for j in range(n):
                    data = src.read(4096)
                    used = min(cap, count-j*cap)
                    if (len(data) != 4096 or curves.PG.unpack_from(data) != (tag, page, i, used)
                            or crc32(data[:-4], seed) != curves.U.unpack_from(data, 4092)[0]):
                        raise ValueError('invalid input page')
                    f.write(data[12:12+used*width])
                    page += 1
        if page*4096 != path.stat().st_size:
            raise ValueError('file size differs from page count')
    return head, counts


def bake(times, original, track, spool, speeds, router, work, short_prior=.60):
    meta = json.loads((spool/'spool.json').read_text())
    edges = spool/'edges.bin'
    with track.open('rb') as f:
        rail = f.read(4096)
    with speeds.open('rb') as f:
        speed = f.read(36)
    if (meta['format'] != 'osm-rail-spool-v1' or meta['missing_allowed']
            or meta['pairs']*EDGE.size != edges.stat().st_size or card.digest(edges) != meta['sha256']
            or rail[:4] != b'RLT1' or rail[132:164].hex() != meta['rail_input_sha256']
            or struct.unpack_from('<4i', rail, 40) != tuple(meta['bbox_e5'])
            or speed != b'RSP1'+bytes.fromhex(meta['sha256'])):
        raise ValueError('use the map spool, speeds and rail layer from the same extract')
    h, ns = unpack(times, work, b'RNS2', stations.HEAD.size, b'RNP1', (
        (None, 4), ('platforms', 12), (None, 24), (None, 4), (None, 16), (None, 1),
        ('runs', 20), ('calls', 20), (None, 1)))
    old, counts = unpack(original, work, b'RGP1', curves.HEAD.size, b'RGD1',
                         list(zip(('original', *TABLES[1:]), [f.size for f in FORMATS])))
    _, version, _, edition, sha, error, radius, gap = curves.HEAD.unpack_from(old)
    if (edition != h[8:40] or sha.hex() != card.digest(times) or version != 1
            or radius != 450 or error != 800 or gap != 1500 or any(old[144:4092])):
        raise ValueError('expected the original 8 m route file for this station edition')
    result = json.loads(subprocess.check_output([router.resolve(), edges.resolve(), speeds.resolve(),
                                                str(ns[2]), str(meta['pairs'])], cwd=work))
    total = ns[7]-ns[6]
    if sum(result[k] for k in ('qualified_source','routed','no_snap','disconnected','no_path',
                               'detour','budget','implausible')) != total:
        raise ValueError('incomplete leg accounting')
    info = ROUTING.pack(b'OSM1', counts[3], bytes.fromhex(card.digest(original)),
                        bytes.fromhex(card.digest(track)), bytes.fromhex(card.digest(speeds)))
    if not .01 <= short_prior <= .99:
        raise ValueError('use a shorter-route prior from .01 to .99')
    info += struct.pack('<4sI4s', b'ALT1', round(short_prior*10000), b'VIA1')
    output = work/'curves.rgp'
    tables = list(zip(FORMATS, (work/k for k in TABLES)))
    if result['routed_shapes'] + counts[3] != (work/'shapes').stat().st_size // curves.SHAPE.size:
        raise ValueError('missing directed track attributes')
    tables.extend([(struct.Struct('<II'), work/'ranges'), (struct.Struct('<IHBB'), work/'limits')])
    sizes = curves.pages(output, edition.hex(), sha.hex(), error//100, radius, gap, tables, info)
    return dict(**result, legs=total, publisher_shapes=counts[3], tables=sizes, short_prior=round(short_prior,4),
                track_sha256=card.digest(track), speed_sha256=card.digest(speeds),
                source_sha256=meta['source_sha256'], attribution=meta['attribution'],
                curve_bytes=output.stat().st_size, curve_sha256=card.digest(output))


def stage(source, generation, spool, speeds, router, target, short_prior=.60, output_generation=None):
    if output_generation is None:
        output_generation = generation+1
    if not generation < output_generation < 0x7fffffff:
        raise ValueError('choose a higher output generation')
    root = source/'FIELDATLAS'
    old = card.editions(root)
    audit = target.parent/(target.name+'.routes.tsv')
    if not old or old[0][0] != generation or target.exists() or audit.exists():
        raise ValueError('check the source generation and choose a new host directory')
    _, slot, previous = old[0]
    layers = dict(previous['layers'])
    def layer(key):
        return card.object_at(root, layers[key]['sha256'])
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        work = Path(tmp)
        report = bake(layer('europe-stations'), layer('europe-curves'), layer('europe-track'),
                      spool, speeds, router, work, short_prior)
        ready = work/'ready'
        dest = ready/'FIELDATLAS'
        layers['europe-curves'] = dict(bytes=report['curve_bytes'], sha256=report['curve_sha256'])
        for key, ref in layers.items():
            obj = card.object_at(dest, ref['sha256'])
            if obj.exists():
                continue
            obj.parent.mkdir(parents=True, exist_ok=True)
            obj.hardlink_to(work/'curves.rgp' if key == 'europe-curves' else layer(key))
        edition = dict(previous, generation=output_generation, layers=layers)
        digest = hashlib.sha256(card.body(edition)).hexdigest()
        manifest = card.body(dict(edition=edition, sha256=digest))+b'\n'
        if len(manifest)>16384:
            raise ValueError('manifest exceeds badge buffer')
        (dest/f'edition{1-slot}.json').write_bytes(manifest)
        if card.editions(dest) != [(output_generation, 1-slot, edition)]:
            raise ValueError('output object verification')
        report.update(generation=output_generation, sha256=digest, objects=len(layers),
                      bytes=sum(r['bytes'] for r in layers.values()))
        shutil.copyfile(card.__file__, ready/'card.py')
        files = sorted(p for p in ready.rglob('*') if p.is_file())
        (ready/'SHA256SUMS').write_text(''.join(f'{card.digest(p)}  {p.relative_to(ready)}\n' for p in files))
        # Keep the host audit outside the transfer directory.
        (work/'routes.tsv').rename(audit)
        ready.rename(target)
    return report


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'spool', 'speeds', 'router', 'target'):
        p.add_argument(name, type=Path)
    p.add_argument('--generation', type=int, required=True)
    p.add_argument('--short-prior', type=float, default=.60)
    p.add_argument('--output-generation', type=int)
    a = p.parse_args()
    print(json.dumps(stage(a.source, a.generation, a.spool, a.speeds, a.router, a.target,
                           a.short_prior, a.output_generation), indent=2))
