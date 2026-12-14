# SPDX-License-Identifier: GPL-3.0-only
"""Order the station directory by direct rail reach in this timetable edition."""
from collections import Counter, defaultdict
from math import asin, cos, hypot, radians, sin, sqrt
import re
import struct
import unicodedata
import zlib

import card
from ride_directory import CAP, ENTRY, LAYERS, PAGE, ROW, pages


def point(y, x):
    if y or x:
        lat, lon = radians(y * .00001), radians(x * .00001)
        return cos(lat)*cos(lon), cos(lat)*sin(lon), sin(lat)


def distances(points, patterns):
    """Longest crow-flight distance to an alighting call on the same train."""
    maximum = [0.] * len(points)
    for calls in patterns:
        for i, (start, flags) in enumerate(calls):
            if (flags & 3) == 1 or not points[start]:
                continue
            x, y, z = points[start]
            # Chord length and great-circle distance have the same ordering.
            best = maximum[start]
            for end, other in calls[i+1:]:
                if ((other >> 2) & 3) == 1 or not points[end]:
                    continue
                a, b, c = points[end]
                best = max(best, (x-a)**2 + (y-b)**2 + (z-c)**2)
            maximum[start] = best
    return [round(12742000 * asin(min(1., sqrt(v)/2))) for v in maximum]


def patterns(f, header, count):
    # The rail export joins through sections before it assigns run numbers.
    # A run can span several timetable pages and several train labels.
    runs = struct.Struct('<8xI2xH4x')
    calls = struct.Struct('<I12xB3x')
    cursor = 0
    seen = set()
    with open(f.name, 'rb') as stream:
        rows = (row for block in pages(stream, header, 7, calls.size)
                for row in calls.iter_unpack(block))
        for block in pages(f, header, 6, runs.size):
            for start, n in runs.iter_unpack(block):
                if start != cursor or n < 2:
                    raise ValueError('Station run range')
                route = tuple(next(rows, None) for _ in range(n))
                if any(c is None or c[0] >= count for c in route):
                    raise ValueError('Station call range')
                cursor += n
                if route not in seen:
                    seen.add(route)
                    yield route
        if next(rows, None) is not None:
            raise ValueError('Extra station calls')


def label(name):
    text = unicodedata.normalize('NFKD', name.decode('latin1').casefold())
    words = re.findall(r'[^\W_]+', ''.join(c for c in text if not unicodedata.combining(c)))
    # Some feeds publish a numbered concourse as part of the name.
    if 'hall' in words:
        at = words.index('hall')
        if 0 < at < len(words)-1 and all(w.isdecimal() for w in words[at+1:]):
            words = words[:at]
    return tuple('saint' if w == 'st' else w for w in words)


def ranked(sites):
    """Group local spellings. Keep each operator's name and original site number."""
    groups = defaultdict(list)
    pins = {}
    members = defaultdict(list)
    labels = [label(row[2]) for row in sites]
    for i, (y, x, _, _) in sorted(enumerate(sites), key=lambda p: (-p[1][3], p[0])):
        key = labels[i]
        group = pins.get((y, x))
        if group is None:
            group = next((g for g in groups[key] if
                          hypot((x-sites[g][1])*1.1132*cos(radians(y*.00001)), (y-sites[g][0])*1.1132) <= 350), i)
        if y or x:
            pins[y, x] = group
            if group not in groups[key]:
                groups[key].append(group)
        members[group].append(i)

    # Insertion order gives the longest journey of the whole group. Put
    # a common, short spelling first. Other spellings remain searchable.
    order = []
    for group, ids in members.items():
        votes = Counter(labels[i] for i in ids)
        def preference(i):
            name = sites[i][2]
            return (-votes[labels[i]], name.isupper(), len(name), name.count(b'-'), -sites[i][3], i)
        order.extend((i, group) for i in sorted(ids, key=preference))
    return order


def keyboard(index, stops, times):
    magic, tables, size, total, digest = struct.unpack_from('<4sHHI32s', index)
    if (magic != b'RDI1' or not 1 <= tables <= 5 or size != CAP or stops.stat().st_size != total * PAGE
            or card.digest(stops) != digest.hex()):
        raise ValueError('Check the ride directory and station names')
    counts = [0] * 5
    sites = []
    with stops.open('rb') as f:
        for i in range(tables):
            sha, _, length, start, n, *_, seed = ENTRY.unpack_from(index, 48 + i*ENTRY.size)
            if not n or f.tell() != start * PAGE:
                raise ValueError('Station range')
            counts[i] = n
            local = []
            for j in range(0, n, CAP):
                pg = f.read(PAGE)
                take = min(n-j, CAP)
                if (pg[:12] != struct.pack('<4sIHH', b'RDS1', start + j//CAP, i, take)
                        or zlib.crc32(pg[:-4], seed) != int.from_bytes(pg[-4:], 'little')):
                    raise ValueError('Station page checksum or address')
                for lat, lon, name in ROW.iter_unpack(pg[12:12+ROW.size*take]):
                    name = name.rstrip(b'\0')
                    if not 0 < len(name) < 40 or b'\0' in name:
                        raise ValueError('Station name')
                    local.append((lat, lon, name))
            path = times((LAYERS + ('trenitalia-times',))[i])
            if path.stat().st_size != length or card.digest(path) != sha.hex():
                raise ValueError('Station timetable edition')
            with path.open('rb') as src:
                header = src.read(PAGE)
                if zlib.crc32(header[:-4]) != seed:
                    raise ValueError('Station timetable header')
                weights = distances([point(y, x) for y, x, _ in local], patterns(src, header, n))
            sites.extend((*row, w) for row, w in zip(local, weights))
        if f.tell() != total * PAGE or len(sites) >= 65535:
            raise ValueError('Station directory size')
    raw = bytearray(struct.pack('<4s32sHH5H2x', b'RKB1', digest, len(sites), tables, *counts))
    order = ranked(sites)
    for site, group in order:
        y, x, name, _ = sites[site]
        raw.extend(struct.pack('<iiHH', y, x, site, group))
        raw.extend(name + b'\0')
    return raw, dict(sites=len(sites), groups=len({g for _, g in order}), raw=len(raw),
                     ranked=sum(bool(row[3]) for row in sites))
