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
    result = set()
    for s in folds(name):
        for start in range(len(s)):
            key = 0
            for i in range(start, min(start + 3, len(s))):
                key = key * RADIX + ALPHABET.index(s[i]) + 1
                result.add(key-1)
    return result


def keys(raw):
    count, = struct.unpack_from('<H', raw, 36)
    # For 1-2 letters, keep the first 512 results in final order. For longer
    # queries the rarest trigram supplies a superset in original rank order.
    seen = defaultdict(set)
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
        for k in grams(name):
            if k >= SHORT:
                postings[k].extend(token)
            elif len(seen[k]) < 512 and group not in seen[k]:
                seen[k].add(group)
                postings[k].extend(token)
    if off != len(raw):
        raise ValueError('Trailing station records')
    offsets = [0]
    for ids in postings:
        offsets.append(offsets[-1]+len(ids))
    directory = struct.pack(f'<{len(offsets)}I', *offsets)
    print(f'{count} stations, {offsets[SHORT]//2} short results, {(offsets[-1]-offsets[SHORT])//2} trigram entries')
    return struct.pack('<I', len(raw)) + raw + directory + b''.join(postings)


def station_grid(raw):
    """Build the same 0.01-degree search strips and record offsets as StationKeys."""
    if len(raw)<52 or raw[:4]!=b'RKB1':
        raise ValueError('Station directory')
    count, = struct.unpack_from('<H', raw, 36)
    strips = [65535]*18001
    links = [65535]*count
    offsets = [0]*count
    pos = 52
    for _ in range(count):
        y, x, site, group = struct.unpack_from('<iiHH', raw, pos)
        if not (-9000000 <= y <= 9000000 and -18000000 <= x <= 18000000 and
                site < count and group < count and not offsets[site]):
            raise ValueError('Station record')
        end = raw.index(0, pos+12, pos+52)
        if end == pos+12:
            raise ValueError('Station name')
        band = (y+9000000)//1000
        links[site], strips[band] = strips[band], site
        offsets[site] = pos
        pos = end+1
    if pos != len(raw):
        raise ValueError('Trailing records in station directory')
    return struct.pack(f'<{count}I{count}H18001H', *offsets, *links, *strips)


def motion_hours(raw):
    """Mark all 90-minute periods that intersect a passage on each MVI1 event page."""
    if len(raw) < 4096 or raw[:8] != b'MVI1\x01\0\x04\0':
        raise ValueError('Motion header')
    seed = zlib.crc32(raw[:4092])
    first, rows, width, count = struct.unpack_from('<IIHH', raw, 120)
    pages = (rows+254)//255
    if (struct.unpack_from('<I', raw, 4092)[0] != seed or not first or
            (width, count) != (16, 255) or (first+pages)*4096 != len(raw)):
        raise ValueError('Motion event table')
    out = bytearray(struct.pack('<I', rows))
    for i in range(pages):
        page = raw[(first+i)*4096:(first+i+1)*4096]
        n = min(count, rows-i*count)
        if (struct.unpack_from('<4sIHH', page) != (b'MVP1', first+i, 3, n) or
                zlib.crc32(page[:4092], seed) != struct.unpack_from('<I', page, 4092)[0]):
            raise ValueError('Motion event page')
        mask = 0
        for a, b in struct.iter_unpack('<II8x', page[12:12+n*width]):
            if not a < b < 14*86400:
                raise ValueError('Motion event time')
            # Include both endpoints. Merge the same periods on all service days.
            lo, hi = a//5400, b//5400
            mask |= ((1 << min(16, hi-lo+1))-1) << (lo % 16)
        out.extend(struct.pack('<H', (mask | (mask >> 16)) & 65535))
    out.extend(struct.pack('<I', zlib.crc32(out)))
    return out


def add_hours(root, layers, cache):
    """Append one directory for each distinct motion object in the edition."""
    seen = set()
    for key, entry in sorted(card.timetable_layers(layers, motion=True)):
        digest = bytes.fromhex(entry['sha256'])
        if digest in seen:
            continue
        seen.add(digest)
        raw = card.object_at(root, entry['sha256']).read_bytes()
        if sha256(raw).digest() != digest:
            raise ValueError(key)
        data = motion_hours(raw)
        cache.extend(struct.pack('<4s32sI', b'MH01', digest, len(data)))
        cache.extend(data)
        print(f'MH01 {key}: {len(data):,} bytes')


def check_cache(blob):
    """Validate all flash pointers against their station records before linking."""
    if blob[:4] != b'QAT1' or len(blob) > 4400000:
        raise ValueError('Check LILY_FAST_ATLAS or regenerate the cache')
    offset, layers = 4, {}
    while offset < len(blob):
        if len(blob)-offset < 40:
            raise ValueError('Short cache directory')
        tag, digest, size = struct.unpack_from('<4s32sI', blob, offset)
        offset += 40
        key = (tag, digest) if tag == b'MH01' else tag
        if key in layers or not size or size > len(blob)-offset:
            raise ValueError('Cache layer size or duplicate')
        data = blob[offset:offset+size]
        if tag == b'MH01':
            if (size < 8 or size != 8+2*((struct.unpack_from('<I', data)[0]+254)//255) or
                    zlib.crc32(data[:-4]) != struct.unpack_from('<I', data, size-4)[0]):
                raise ValueError('Motion hour directory')
        layers[key] = digest, data
        offset += size
    if b'RLS1' in layers:
        import wide_rails
        wide_rails.check(layers[b'RLS1'][1])
    if b'KEY1' in layers:
        raise ValueError('Rebuild the station cache with timetable ranks')
    if b'KIX1' in layers and b'KEY2' not in layers:
        raise ValueError('Missing station directory')
    if b'KEY2' not in layers:
        return
    digest, data = layers[b'KEY2']
    n, = struct.unpack_from('<I', data)
    raw = data[4:4+n]
    expected = station_grid(raw)
    if layers.get(b'KIX1', (digest, expected)) != (digest, expected):
        raise ValueError('Station grid differs from the name table')
    count, = struct.unpack_from('<H', raw, 36)
    posts = data[4+n+4*(BUCKETS+1):]
    offsets = struct.unpack_from(f'<{BUCKETS+1}I', data, 4+n)
    if offsets[0] or offsets[-1] != len(posts) or any(b<a or b%2 for a,b in zip(offsets, offsets[1:])):
        raise ValueError('Station posting offsets')
    if any(i >= count for i, in struct.iter_unpack('<H', posts)):
        raise ValueError('Station posting ID')


def wide_map(raw):
    """Reuse the checked ESC1 reader for a small-scale coastline and city layer."""
    from shapely.geometry import LineString
    from mapterhorn_grid import EUROPE, LON0, LAT0, MX, MY
    bounds = [[round((u-origin)*d/16) for u in ends] for origin,d,ends in
              ((LON0,MX,EUROPE[::2]), (LAT0,MY,EUROPE[1::2]))]
    if raw[:4] != b'ESC1':
        raise ValueError('Scenery header')
    x0, y0, nx, ny, first = struct.unpack_from('<hhHHI', raw, 44)
    pages = 3 + (nx*ny+40)//41
    data = bytearray(pages*512)
    # This layer uses only level 2. Keep the two reserved directory pages.
    for i in range(2):
        struct.pack_into('<hhHHI', data, 20+i*12, 0, 0, 1, 1, i+1)
    struct.pack_into('<hhHHI', data, 44, x0, y0, nx, ny, 3)
    for k in range(nx*ny):
        pos, size, crc = struct.unpack_from('<III', raw, 512*(first+k//41)+12+12*(k%41))
        if not size:
            continue
        if zlib.crc32(raw[pos:pos+size]) != crc:
            raise ValueError('Scenery tile')
        stop = pos+size
        tile = (x0 + k%nx, y0 + k//nx)
        paths, names = struct.unpack_from('<HH', raw, pos)
        pos += 5
        coast, cities = [], []
        for _ in range(paths):
            river, n = struct.unpack_from('<BH', raw, pos)
            pos += 3
            pts = list(struct.iter_unpack('<HH', raw[pos:pos+n*4]))
            pos += n*4
            if river:
                continue
            def emit(line):
                if len(line)<2:
                    return
                simple = LineString(line).simplify(110, preserve_topology=False)
                if simple.length >= 360:
                    coast.append(simple.coords)
            # Tile cuts close the water polygons. Remove them before simplification.
            line = [pts[0]]
            for a, b in zip(pts, pts[1:]):
                if any(u == v and (u in (0, 16384) or tile[j]*16384+u in bounds[j])
                       for j, (u, v) in enumerate(zip(a, b))):
                    emit(line)
                    line = []
                line.append(b)
            emit(line)
        for _ in range(names):
            n = 9+raw[pos+8]
            if raw[pos+4] == 1 and raw[pos+5] >= 201:
                cities.append(raw[pos:pos+n])
            pos += n
        if pos != stop:
            raise ValueError('Scenery layout')
        if not coast and not cities:
            continue
        body = bytearray(struct.pack('<HHB', len(coast), len(cities), 0))
        for line in coast:
            body.extend(struct.pack('<BH', 1, len(line)))
            for x, y in line:
                body.extend(struct.pack('<HH', int(x), int(y)))
        body.extend(b''.join(cities))
        struct.pack_into('<III', data, 512*(3+k//41)+12+12*(k%41), len(data), len(body), zlib.crc32(body))
        data.extend(body)
    struct.pack_into('<4sHHIII', data, 0, b'ESC1', 1, 3, len(data), pages*512, 0x43484731)
    tag = zlib.crc32(data[:508])
    struct.pack_into('<I', data, 508, tag)
    for page in range(1, pages):
        pos = 512*page
        struct.pack_into('<4sII', data, pos, b'ESI2', page, tag)
        struct.pack_into('<I', data, pos+508, zlib.crc32(data[pos:pos+508]))
    return data


def build(root, rail_pbf=None, *, compact=False, hours=False):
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
    # The index binds all timetable hashes and the site directory. Rebuild
    # the rank order even for cards with a legacy keyboard on SD.
    from station_order import keyboard
    def layer(key):
        return card.object_at(root, layers[key]['sha256'])
    rows, _ = keyboard(layer('ride-index').read_bytes(), layer('ride-stops'), layer)
    include(b'KEY2', 'ride-index', lambda _: keys(rows))
    if not compact:
        include(b'KIX1', 'ride-index', lambda _: station_grid(rows))
    include(b'SEA1', 'europe-scenery', wide_map)
    if rail_pbf:
        import wide_rails
        include(b'RLS1', 'europe-track', lambda track: wide_rails.build(track, rail_pbf))
    if hours:
        add_hours(root, layers, output)
    check_cache(output)
    return output


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('root', type=Path, help='FIELDATLAS directory')
    p.add_argument('cache', type=Path)
    p.add_argument('--rail-pbf', type=Path, help='Filtered OSM rail input for the wide vector layer')
    p.add_argument('--compact', action='store_true',
                   help='Build the station grid in PSRAM at first use to leave flash for Bluetooth')
    p.add_argument('--motion-hours', action='store_true',
                   help='Include time masks for moving-train searches')
    args = p.parse_args()
    args.cache.write_bytes(build(args.root, args.rail_pbf, compact=args.compact, hours=args.motion_hours))
