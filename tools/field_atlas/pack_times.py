#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build optional sector-aligned timetable pages for an existing SD edition."""
import argparse
from collections import Counter
import ctypes as C
import ctypes.util
import hashlib
import os
from pathlib import Path
import struct
import tempfile
import zlib

from card import editions, object_at

PAGE = 4096
SECTOR = 512
GROUP = 32
HEADER = 64
MAX_SECTORS = 6  # Seven buys less than one typical S3 decode.
WIDTHS = (4, 12, 24, 4, 16, 1, 20, 20, 1)
MOTION_WIDTHS = (8, 20, 8, 16)
ROW_WIDTHS = {b'RNP1': WIDTHS, b'MVP1': MOTION_WIDTHS}


class Lz4:
    def __init__(self, limit=PAGE):
        lib = C.CDLL(ctypes.util.find_library('lz4') or 'liblz4.so')
        ptr, num = C.c_void_p, C.c_int
        self.encode = lib.LZ4_compress_HC
        self.encode.argtypes = [ptr, ptr, num, num, num]
        self.decode = lib.LZ4_decompress_safe
        self.decode.argtypes = [ptr, ptr, num, num]
        self.buffer = C.create_string_buffer(limit + limit//255 + 16)
        self.output = C.create_string_buffer(limit)

    def block(self, page):
        n = len(page)
        if n > len(self.output):
            raise ValueError('LZ4 block exceeds workspace')
        size = self.encode(page, self.buffer, n, len(self.buffer), 12)
        if (size <= 0 or self.decode(self.buffer, self.output, size, n) != n
                or self.output[:n] != page):
            raise ValueError('LZ4 page round trip')
        return self.buffer.raw[:size]


def sectors(size):
    return (size + SECTOR - 1) // SECTOR


def encode(codec, page, number, shuffle):
    encoded = codec.block(page)
    plain = sectors(8 + len(encoded))
    width = 0
    widths = ROW_WIDTHS.get(page[:4])
    if shuffle and widths:
        table = struct.unpack_from('<H', page, 8)[0]
        if table < len(widths) and widths[table] > 1:
            w = widths[table]
            # Group equal byte positions of consecutive rows. The header and CRC stay in place.
            rows = page[12:-4]
            candidate = codec.block(page[:12] + b''.join(rows[i::w] for i in range(w)) + page[-4:])
            if sectors(8 + len(candidate)) < plain:
                encoded, width = candidate, w
    count = sectors(8 + len(encoded))
    if count > MAX_SECTORS:
        return b'', 0, plain
    header = struct.pack('<HHI', len(encoded), width, zlib.crc32(page, number))
    return (header + encoded).ljust(count * SECTOR, b'\0'), width, plain


def pack(src, dest, entry, shuffle=True):
    size = entry['bytes']
    if size % PAGE or not PAGE <= size <= 1 << 30:
        raise ValueError('Check timetable page alignment and length')
    pages = size // PAGE
    first = sectors(HEADER + 16 * ((pages + GROUP - 1) // GROUP))
    index = bytearray(first * SECTOR)
    h = hashlib.sha256()
    codec = Lz4()
    stats = Counter()
    dest.parent.mkdir(exist_ok=True, parents=True)
    with tempfile.NamedTemporaryFile(dir=dest.parent, delete=False) as out:
        try:
            out.seek(len(index))
            with src.open('rb') as f:
                for base in range(0, pages, GROUP):
                    start, mask = out.tell() // SECTOR, 0
                    for i in range(min(GROUP, pages-base)):
                        page = f.read(PAGE)
                        if len(page) != PAGE:
                            raise ValueError('Short timetable page')
                        h.update(page)
                        block, width, plain = encode(codec, page, base+i, shuffle)
                        count = len(block) // SECTOR
                        mask |= count << (3*i)
                        stats['shuffled' if width else 'plain' if count else 'raw'] += 1
                        stats['plain_sectors'] += plain if plain <= MAX_SECTORS else 8
                        out.write(block)
                    struct.pack_into('<I12s', index, HEADER + 16*(base//GROUP),
                                     start, mask.to_bytes(12, 'little'))
                if f.read(1) or h.hexdigest() != entry['sha256']:
                    raise ValueError('Source differs from edition')
            length = out.tell()
            struct.pack_into('<4sII32s', index, 0, b'TP01', size, length, h.digest())
            struct.pack_into('<I', index, 44, zlib.crc32(index))
            out.seek(0)
            out.write(index)
            out.flush()
            os.fsync(out.fileno())
            os.replace(out.name, dest)
        finally:
            Path(out.name).unlink(missing_ok=True)
    return dict(pages=pages, index=len(index), bytes=length, **stats)


def layers(entries, motion=False, stations=False):
    for key, entry in entries.items():
        station = key == 'europe-stations' or key.endswith('-times')
        if (station and not motion) or (key.endswith('-motion') and not stations):
            yield key, entry


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('stage', type=Path)
    parser.add_argument('output', type=Path, help='Local directory for the optional FIELDATLAS/fast tree')
    parser.add_argument('--plain', action='store_true', help='Compare LZ4 alone with the byte-plane filter')
    subset = parser.add_mutually_exclusive_group()
    subset.add_argument('--motion', action='store_true', help='Pack only the moving-train indexes')
    subset.add_argument('--stations', action='store_true', help='Pack only the station tables')
    args = parser.parse_args()
    root = args.stage / 'FIELDATLAS'
    available = editions(root, check=False)
    if not available:
        parser.error('Select a complete staging directory')
    for key, entry in layers(available[0][2]['layers'], args.motion, args.stations):
        h = entry['sha256']
        path = args.output / 'FIELDATLAS' / 'fast' / (h + '.lz4')
        print(key, pack(object_at(root, h), path, entry, not args.plain), flush=True)


if __name__ == '__main__':
    main()
