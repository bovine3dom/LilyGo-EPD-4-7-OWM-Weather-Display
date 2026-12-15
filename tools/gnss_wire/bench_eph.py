#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Make a local GPS-only input for the stationary L76K acquisition test."""
import argparse
import base64
import hashlib
from pathlib import Path
import struct

HEADER = Path(__file__).resolve().parents[2] / 'firmware/atlas_pro/.pio/bench_eph.h'


def orbits(data):
    raw = base64.b64decode(b''.join(data.split()), validate=True)
    pos = raw.index(b'\xba\xce')
    slots = {}
    while pos < len(raw):
        sync, size, cls, kind = struct.unpack_from('<HHBB', raw, pos)
        if sync != 0xceba or size % 4 or pos + size + 10 > len(raw):
            raise ValueError('bad CASIC frame')
        frame = raw[pos:pos + size + 10]
        pos += len(frame)
        words = struct.unpack_from(f'<{size // 4 + 2}I', frame, 2)
        if sum(words[:-1]) % (1 << 32) != words[-1]:
            raise ValueError('bad message checksum')
        if (cls, kind) != (8, 7):
            continue
        if size != 72 or sum(words[2:-1]) % (1 << 32) != words[1]:
            raise ValueError('bad GPS check word')
        sv = frame[74]
        if sv in slots or sv not in range(1, 33):
            raise ValueError('bad GPS satellite number')
        slots[sv] = frame
    if len(slots) != 32:
        raise ValueError('need one record per GPS satellite')
    return b''.join(slots[i] for i in range(1, 33))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('file', type=Path, help='local casic.base64 from the Espruino mirror')
    block = orbits(parser.parse_args().file.read_bytes())
    HEADER.parent.mkdir(parents=True, exist_ok=True)
    HEADER.write_text('static const unsigned char benchEph[]={' + ','.join(map(str, block)) + '};\n')
    print(hashlib.sha256(block).hexdigest(), HEADER)
