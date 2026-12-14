#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare H3 and square chunks on the same one-bit terrain and the same Walensee cameras."""
import argparse
from collections import OrderedDict
import json
import math
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

import numpy as np
from PIL import Image

from h3_chunks import Directory, Hexes, Squares
from mapterhorn_grid import LAT0, LON0, MX, MY
from pack_times import Lz4, sectors

ROOT = Path(__file__).resolve().parents[2]
BLOCK = 64
BYTES = BLOCK*BLOCK//8
W, H = 540, 920
Y, X = np.ogrid[-H//2:H//2, -W//2:W//2]


def build(exe):
    subprocess.run(['g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-DH752_EUROPE',
                    '-Itests/atlas_fake', '-Itests/h752_fake', '-Itests/atlas_sd',
                    'tools/field_atlas/relief_probe.cpp', '-lz', '-lcrypto', '-o', exe], cwd=ROOT, check=True)


def render(exe, stage, cameras):
    requests = ''.join(' '.join(map(str, row)) + '\n' for row in cameras)
    data = subprocess.check_output([exe, stage], input=requests.encode())
    frames = np.frombuffer(data, np.uint8).reshape((len(cameras), W, 120))
    return np.unpackbits(frames[:, ::-1, :H//8], axis=-1).transpose(0, 2, 1)


def trace(scale):
    data = (ROOT / 'firmware/atlas_pro/replay.bin').read_bytes()
    last = -30
    for t, (lat, lon, v, angle) in enumerate(struct.iter_unpack('<iiHH', data[12:])):
        if lat == -2**31 or t-last < 30:
            continue
        last = t
        x, y = round((lon*1e-7-LON0)*MX), round((lat*1e-7-LAT0)*MY)
        a = math.radians(angle/100)
        yield (x, y, scale, math.sin(a), math.cos(a)), v*.30


def addresses(camera):
    x, y, scale, u, v = camera
    # Pixel centres on the earth-fixed, north-up sheet. Raster y points south.
    return (np.rint(x/scale + v*X - u*Y).astype('i4'),
            np.rint(-y/scale + u*X + v*Y).astype('i4'))


def visible(camera):
    x, y = addresses(camera)
    # Recover the exact footprint, including single pixels at a rotated corner.
    a, b = int(x.min())//BLOCK, int(y.min())//BLOCK
    row = int(x.max())//BLOCK - a + 1
    used = np.flatnonzero(np.bincount(((y//BLOCK-b)*row + x//BLOCK-a).ravel()))
    return {(a+int(i)%row, b+int(i)//row) for i in used}


def bake(exe, stage, scale, views):
    active = set().union(*(v | p for v, p in views))
    left, top = (min(a)//8*8-16 for a in zip(*active))
    right, bottom = ((max(a)//8+1)*8+16 for a in zip(*active))
    origins = [(x, y) for y in range(top, bottom, 8) for x in range(left, right, 8)]
    # Crop with a guard on all four sides. The badge sets hatch phase in world coordinates.
    cameras = [((x+4)*BLOCK*scale, -(y+4)*BLOCK*scale, scale, 0, 1) for x, y in origins]
    blocks = {}
    for i in range(0, len(origins), 24):
        frames = render(exe, stage, cameras[i:i+24])
        for (x, y), frame in zip(origins[i:i+24], frames):
            part = frame[H//2-256:H//2+256, W//2-256:W//2+256]
            rows = np.packbits(part, axis=1).reshape(8, BLOCK, 8, BLOCK//8)
            for a in range(8):
                for b in range(8):
                    blocks[x+a, y+b] = rows[b, :, a].tobytes()
    return blocks


def compare(exe, stage, scale, blocks, output):
    left, top = map(min, zip(*blocks))
    right, bottom = map(max, zip(*blocks))
    mosaic = np.empty(((bottom-top+1)*BLOCK, (right-left+1)*BLOCK), np.uint8)
    for (a, b), block in blocks.items():
        x, y = (a-left)*BLOCK, (b-top)*BLOCK
        mosaic[y:y+BLOCK, x:x+BLOCK] = np.unpackbits(np.frombuffer(block, np.uint8)).reshape(BLOCK, BLOCK)
    angles = (0, 15, 45, 87.6, 90)
    cameras = [(round(16786/scale)*scale, round(1325/scale)*scale, scale,
                math.sin(math.radians(a)), math.cos(math.radians(a))) for a in angles]
    results = []
    for a, camera, direct in zip(angles, cameras, render(exe, stage, cameras)):
        x, y = addresses(camera)
        tiles = mosaic[y-top*BLOCK, x-left*BLOCK]
        changed = int(np.count_nonzero(direct ^ tiles))
        if a == 0 and changed > direct.size*.001:
            raise ValueError(f'Check global alignment: {changed} differing pixels')
        def isolated(image):
            m = np.pad(image, 1)
            near = sum(m[i:i+H, j:j+W] for i in range(3) for j in range(3))
            return int(np.count_nonzero((near == 1) & image))
        results.append(dict(angle=a, differing_pixels=changed, direct_ink=int(direct.sum()),
                            tile_ink=int(tiles.sum()), isolated=[isolated(direct), isolated(tiles)]))
        if a in (0, 45, 87.6):
            Image.fromarray(255-255*np.hstack([direct, tiles])).save(output / f'compare-{scale}-{a}.png')
    return results


def chunks(directory, blocks, codec, regular):
    # The index, addresses and links stay hot. Include their initial sector cost.
    index = directory.raster()
    links = directory.rings()
    owners = {}
    for p, (chunk, offset) in zip(sorted(blocks, key=lambda a: (a[1], a[0])), struct.iter_unpack('<HH', index)):
        assert directory.groups[directory.keys[chunk]][offset] == p
        owners[p] = chunk
    size, stored = [], []
    for k in directory.keys:
        raw = b''.join(blocks[p] for p in directory.groups[k])
        size.append(len(raw))
        stored.append(min(len(raw), 512*sectors(len(codec.block(raw)))))
    # The regular grid has implicit owners and neighbours. H3 needs both lists
    # and a compact 32-bit cell key beside each offset, length and checksum.
    overhead = 0 if regular else len(index) + len(links) + 4*len(size)
    catalogue = 512*sectors(64+12*len(size)+overhead)
    return owners, size, stored, catalogue


def replay(views, directory, info, policy, budget):
    owners, size, stored, catalogue = info
    hot = OrderedDict()
    used = misses = total = reads = prefetched = first = late_frames = 0
    for i, (view, ahead) in enumerate(views):
        active = {owners[p] for p in view}
        if sum(size[k] for k in active) > budget:
            raise ValueError('Visible chunks exceed the test cache')
        late = False
        for k in sorted(active):
            if k not in hot:
                used += size[k]
                total += stored[k]
                reads += 1
                if i:
                    misses += stored[k]
                    late = True
                else:
                    first += stored[k]
            hot[k] = True
            hot.move_to_end(k)
        late_frames += late
        while used > budget:
            used -= size[hot.popitem(last=False)[0]]
        if policy == 'demand':
            continue
        ring = {j for k in active for j in directory.links[k]} - active
        want = {owners[p] for p in ahead} - active
        priority = want & ring if policy == 'directed' else ring
        # Assume at most 16 KiB of speculative reads between two camera updates.
        room = 16384
        for k in sorted(priority - hot.keys()):
            if stored[k] > room:
                continue
            while used+size[k] > budget and next(iter(hot)) not in active:
                used -= size[hot.popitem(last=False)[0]]
            if used+size[k] > budget:
                continue
            hot[k] = True
            used += size[k]
            room -= stored[k]
            total += stored[k]
            prefetched += stored[k]
            reads += 1
    return dict(first=first, later=misses, late_frames=late_frames, speculative=prefetched,
                total=total+catalogue, reads=reads)


def run(exe, stage, output, scale, budget):
    views = []
    for camera, travel in trace(scale):
        x, y, _, u, v = camera
        ahead = round(x+travel*u), round(y+travel*v), scale, u, v
        views.append((visible(camera), visible(ahead)))
    blocks = bake(exe, stage, scale, views)
    comparison = compare(exe, stage, scale, blocks, output)
    codec = Lz4(256*BYTES)
    result = dict(scale=scale, frames=len(views), sample_bytes=len(blocks)*BYTES, cache_bytes=budget,
                  quality=comparison, layouts={})
    # Compare similar *measured* densities, then use a smaller grouping on both sides.
    for res, width in ([(5, 6), (6, 2)] if scale == 40 else [(6, 8), (7, 3)]):
        for label, grouping in [(f'h3-{res}', Hexes(res, scale*BLOCK)), (f'square-{width}', Squares(width))]:
            directory = Directory(blocks, grouping)
            info = chunks(directory, blocks, codec, isinstance(grouping, Squares))
            report = dict(chunks=len(directory.groups), index=info[-1], data=sum(info[2]),
                          peak=max(info[1]))
            for policy in ('demand', 'ring', 'directed'):
                report[policy] = replay(views, directory, info, policy, budget)
            result['layouts'][label] = report
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('stage', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--kib', type=int, default=384)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / 'relief'
        build(exe)
        for scale in (40, 12):
            result = run(exe, args.stage, args.output, scale, args.kib*1024)
            (args.output/f'chunks-{scale}.json').write_text(json.dumps(result, indent=2)+'\n')
            print(json.dumps(result), flush=True)


if __name__ == '__main__':
    main()
