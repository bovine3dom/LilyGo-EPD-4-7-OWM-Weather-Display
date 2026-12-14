#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Bake the badge's four ink levels in H3 order. Keep the final hatch in screen coordinates."""
import argparse
from collections import Counter
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

from card import digest as sha256, editions, object_at
from chunk_trial import build
from h3_chunks import cell_at, key
from mapterhorn_grid import chart, SIDE
from pack_times import Lz4, PAGE, sectors


def voids(root, catalogue, extent):
    """Keep the original lower-resolution fallback in holes in the detailed DEM."""
    left, bottom, nx, ny = extent
    for i in range(struct.unpack_from('<H', catalogue, 6)[0]):
        pos = 64 + 184*i
        x, y, right, top = struct.unpack_from('<hhhh', catalogue, pos)
        if x >= left+nx or y >= bottom+ny or right <= left or top <= bottom:
            continue
        name = catalogue[pos+44:pos+76].hex()
        path = object_at(root, name)
        if sha256(path) != name:
            raise ValueError('Height object differs from the catalogue')
        width = right-x
        count = width*(top-y)
        with path.open('rb') as f:
            data = f.read(512*(1+(count+40)//41))
        if data[:4] != b'EGD1' or struct.unpack_from('<hhHH', data, 8) != (x, y, width, top-y):
            raise ValueError('Check regional tile extent')
        for k in range(count):
            entry = 512*(1+k//41) + 12 + 12*(k%41)
            if struct.unpack_from('<IIHh', data, entry) == (0, 0, 0, -32768):
                yield x+k%width, y+k//width


def pack(stage, output, exe, bounds):
    root = stage/'FIELDATLAS'
    available = editions(root, check=False)
    if not available:
        raise ValueError('Select a complete staging directory')
    digest = available[0][2]['layers']['field-detail-regions']['sha256']
    catalogue = object_at(root, digest).read_bytes()
    if catalogue[:4] != b'ERG1':
        raise ValueError('Check the regional atlas')
    x0, y0, nx, ny = struct.unpack_from('<hhHH', catalogue, 12)
    if bounds:
        x, y, right, top = chart(bounds)
        if not (x0 <= x < right <= x0+nx and y0 <= y < top <= y0+ny):
            raise ValueError('Select coordinates inside the regional atlas')
        x0, y0, nx, ny = x, y, right-x, top-y
    size = 1 + (nx*ny+30)//31
    index = bytearray(size*512)
    stats = Counter()
    missing = set(voids(root, catalogue, (x0, y0, nx, ny)))
    slots = []
    for y in range(y0, y0+ny):
        for x in range(x0, x0+nx):
            if (x, y) in missing:
                tile = (y-y0)*nx+x-x0
                struct.pack_into('<I', index, (1+tile//31)*512 + 12 + 16*(tile%31), 0xffffffff)
                stats['fallback'] += 1
                continue
            h = cell_at((x+.5)*SIDE, (y+.5)*SIDE, 4)
            slots.append((key(h, 4), x, y))
    slots.sort()
    codec = Lz4()
    dest = output/'FIELDATLAS'/'fast'/(digest+'.p96')
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=dest.parent, delete=False) as f:
        try:
            f.seek(len(index))
            for start in range(0, len(slots), 256):
                batch = slots[start:start+256]
                requests = ''.join(f'{x} {y}\n' for _, x, y in batch)
                data = subprocess.check_output([exe, stage, '--tones'], input=requests.encode())
                if len(data) != len(batch)*PAGE:
                    raise ValueError('Short ink level pass')
                for i, (h, x, y) in enumerate(batch):
                    tile = (y-y0)*nx+x-x0
                    raw = data[i*PAGE:i*PAGE+PAGE]
                    pos = (1+tile//31)*512 + 12 + 16*(tile%31)
                    if raw == bytes(PAGE):
                        stats['empty'] += 1
                        continue
                    block = codec.block(raw)
                    if sectors(len(block)) > 6:
                        block = raw
                        stats['raw'] += 1
                    else:
                        stats['lz4'] += 1
                    struct.pack_into('<IIII', index, pos, h, f.tell(), len(block), zlib.crc32(raw, tile))
                    f.write(block.ljust(sectors(len(block))*512, b'\0'))
            length = f.tell()
            struct.pack_into('<4shhHHI32s', index, 0, b'IP96', x0, y0, nx, ny, length, bytes.fromhex(digest))
            tag = zlib.crc32(index[:508])
            struct.pack_into('<I', index, 508, tag)
            for i in range(1, size):
                p = i*512
                struct.pack_into('<4sII', index, p, b'IX96', i, tag)
                struct.pack_into('<I', index, p+508, zlib.crc32(index[p:p+508]))
            f.seek(0)
            f.write(index)
            f.flush()
            os.fsync(f.fileno())
            os.replace(f.name, dest)
        finally:
            Path(f.name).unlink(missing_ok=True)
    return dict(extent=(x0, y0, nx, ny), index=len(index), bytes=length, **stats)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('stage', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--bounds', type=float, nargs=4, metavar=('WEST', 'SOUTH', 'EAST', 'NORTH'))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp)/'relief'
        build(exe)
        print(pack(args.stage, args.output, exe, args.bounds))
