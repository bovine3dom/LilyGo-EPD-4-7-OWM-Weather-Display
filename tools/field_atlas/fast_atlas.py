#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build a read-only application cache for a local SD edition."""
import argparse
from collections import defaultdict
from hashlib import sha256
from pathlib import Path
import struct
import zlib

import card

ALPHABET = 'abcdefghijklmnopqrstuvwxyz0123456789 '
RADIX = len(ALPHABET)
SHORT = RADIX + RADIX**2
BUCKETS = SHORT + RADIX**3
# Use the same Latin-1 folding and punctuation rules as station_name.h.
LATIN = 'aaaaaaaceeeeiiiidnoooooxouuuuypsaaaaaaaceeeeiiiidnoooooxouuuuypy'


def folds(name):
    for spaces in (False, True):
        s = ''
        for b in name:
            if len(s) >= 63:
                break
            c = LATIN[b-192] if b >= 192 else chr(b).lower()
            if b == 223:
                s += 's'
            if c in ALPHABET:
                s += c
            elif spaces:
                s += ' '
        yield s


def grams(name):
    result = {}
    for s in folds(name):
        for start in range(len(s)):
            key = 0
            for i in range(start, min(start + 3, len(s))):
                key = key * RADIX + ALPHABET.index(s[i]) + 1
                quality = 1 if start else 3 if i+1 == len(s) else 2
                result[key-1] = max(result.get(key-1, 0), quality)
    return result


def keys(packed):
    raw = zlib.decompress(packed[4:])
    if len(raw) != struct.unpack_from('<I', packed)[0] or raw[:4] != b'RKB1':
        raise ValueError('Station directory')
    count, = struct.unpack_from('<H', raw, 36)
    # For 1-2 letters, keep the first 512 results in final order. For longer
    # queries the rarest trigram supplies a superset in original rank order.
    seen = defaultdict(set)
    ranked = defaultdict(list)
    postings = [bytearray() for _ in range(BUCKETS)]
    off = 52
    for _ in range(count):
        y, x, site, group = struct.unpack_from('<iiHH', raw, off)
        end = raw.index(0, off+12)
        name = raw[off+12:end]
        off = end+1
        if not (x or y):
            continue
        token = struct.pack('<H', site)
        for k, quality in grams(name).items():
            if k >= SHORT:
                postings[k].extend(token)
            elif group not in seen[k]:
                seen[k].add(group)
                ranked[k].append((-quality, token))
    if off != len(raw):
        raise ValueError('Trailing station records')
    for k, rows in ranked.items():
        postings[k] = b''.join(v for _, v in sorted(rows, key=lambda a: a[0])[:512])
    offsets = [0]
    for ids in postings:
        offsets.append(offsets[-1]+len(ids))
    directory = struct.pack(f'<{len(offsets)}I', *offsets)
    print(f'{count} stations, {offsets[SHORT]//2} short results, {(offsets[-1]-offsets[SHORT])//2} trigram entries')
    return struct.pack('<I', len(raw)) + raw + directory + b''.join(postings)


def build(root):
    editions = card.editions(root)
    if not editions:
        raise ValueError('Select a verified FIELDATLAS directory')
    layers = editions[0][2]['layers']
    output = bytearray(b'QAT1')
    def include(tag, source, bake):
        digest = layers[source]['sha256']
        raw = card.object_at(root, digest).read_bytes()
        if sha256(raw).hexdigest() != digest:
            raise ValueError(source)
        data = bake(raw)
        output.extend(struct.pack('<4s32sI', tag, bytes.fromhex(digest), len(data)))
        output.extend(data)
        print(f'{tag.decode()}: {len(data):,} bytes')
    include(b'KEY1', 'ride-keyboard', keys)
    return output


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('root', type=Path, help='FIELDATLAS directory')
    p.add_argument('cache', type=Path)
    args = p.parse_args()
    args.cache.write_bytes(build(args.root))
