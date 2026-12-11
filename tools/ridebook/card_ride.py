#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Collect a private ride from FIELDLOG folders for one badge boot."""
import argparse
from collections import Counter
from difflib import SequenceMatcher
import json
import os
from pathlib import Path
import re
import struct
import zlib

from decode_flight import ROW

BREAK = bytes(ROW.size)  # Existing ride tools treat this as a damaged slot.
SEGMENT = 1024 * 1024
FLASH = 52377 * ROW.size
NAME = re.compile(r'[0-9a-f]{8}\.RID', re.I)


def read_limited(path, limit):
    with path.open('rb') as f:
        data = f.read(limit + 1)
    if len(data) > limit:
        raise ValueError(f'unexpected file size: {path.name}')
    return data


def rows(data):
    for pos in range(0, len(data), ROW.size):
        item = data[pos:pos + ROW.size]
        if (len(item) == ROW.size and item[:4] == b'RLG1'
                and zlib.crc32(item[:-4]) == int.from_bytes(item[-4:], 'little')):
            yield item
        else:
            yield BREAK


def boot(row):
    return struct.unpack_from('<I', row, 4)[0]


def tick(row):
    return struct.unpack_from('<I', row, 8)[0]


def merge(sd, flash):
    # Match exact records in order. Never sort fragments with the same timestamp.
    a0 = b0 = 0
    out = []
    for a, b, count in SequenceMatcher(lambda x: x == BREAK, sd, flash, autojunk=False).get_matching_blocks():
        x, y = sd[a0:a], flash[b0:b]
        if x and y:
            if BREAK in x or BREAK in y:
                raise ValueError('damaged overlapping gap: keep the two exports separate')
            base = tick(x[0])
            def elapsed(row):  # Relative to the start of this gap; millis() can wrap.
                return (tick(row) - base + 2**31) % 2**32 - 2**31
            xlo, xhi = min(map(elapsed, x)), max(map(elapsed, x))
            ylo, yhi = min(map(elapsed, y)), max(map(elapsed, y))
            if max(xhi, yhi) - min(xlo, ylo) >= 2**31:
                raise ValueError('ambiguous clock interval: keep the two exports separate')
            if xhi < ylo:
                out.extend(x + y)
            elif yhi < xlo:
                out.extend(y + x)
            else:
                raise ValueError('ambiguous gap: keep the two exports separate')
        else:
            out.extend(x or y)
        out.extend(sd[a:a + count]); a0, b0 = a + count, b + count
    union = Counter(sd) | Counter(flash)
    if any(n != union[k] for k, n in Counter(out).items() if k != BREAK):
        raise ValueError('out-of-order mirror: keep the two exports separate')
    return out


def collect(folders, flash=None):
    stats = dict(files=0, card_slots=0, damaged_slots=0, missing_segments=0, session_breaks=0)
    sd, boots, used, edges = [], set(), set(), []
    for folder in folders:
        if folder.resolve() in used:
            raise ValueError('duplicate session folder')
        used.add(folder.resolve())
        files = sorted((int(p.stem, 16), p) for p in folder.iterdir()
                       if NAME.fullmatch(p.name) and not p.is_symlink() and p.is_file())
        if not files:
            raise ValueError('select a FIELDLOG session folder with .RID segments')
        start = len(sd)
        prev = 0
        for number, path in files:
            if number <= prev:
                raise ValueError('invalid or duplicate segment number')
            if number > prev + 1:
                sd.append(BREAK); stats['missing_segments'] += number - prev - 1
            for row in rows(read_limited(path, SEGMENT)):
                if row == BREAK:
                    stats['damaged_slots'] += 1
                else:
                    boots.add(boot(row))
                sd.append(row); stats['card_slots'] += 1
            prev = number; stats['files'] += 1
        if start and len(sd) > start:
            before = next((r for r in reversed(sd[:start]) if r != BREAK), None)
            after = next((r for r in sd[start:] if r != BREAK), None)
            if before and after and (before == after or (tick(after) - tick(before)) % 2**32 >= 2**31):
                raise ValueError('select session folders in recording order')
            edges.append(start)
    if len(boots) != 1:
        raise ValueError('select sessions from one badge boot')
    local = []
    if flash is not None:
        data = read_limited(flash, FLASH)
        if len(data) % ROW.size:
            raise ValueError('expected a private internal .ride export')
        target = next(iter(boots))
        in_boot, damaged = False, 0
        for row in rows(data):
            if row == BREAK:
                damaged += int(in_boot)
                continue
            in_boot = boot(row) == target
            if in_boot:
                local.extend([BREAK] * damaged); local.append(row)
            damaged = 0
        stats['flash_slots'] = len(local)
    # Keep a time-series break at each retry unless the flash log also spans that boundary.
    if edges:
        locations = {r: i for i, r in enumerate(local) if r != BREAK}
        counts = Counter(local)
        for at in reversed(edges):
            left, right = sd[at - 1:at + 1]
            if counts[left] == counts[right] == 1 and left in locations and right in locations and locations[left] < locations[right]:
                continue
            sd.insert(at, BREAK); stats['session_breaks'] += 1
    if local:
        sd = merge(sd, local)
    stats['output_slots'] = len(sd)
    return b''.join(sd), stats


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('output', type=Path)
    p.add_argument('sessions', type=Path, nargs='+', help='session folders from one boot, in recording order')
    p.add_argument('--flash', type=Path, help='optional internal .ride export')
    a = p.parse_args()
    try:
        data, stats = collect(a.sessions, a.flash)
        with open(a.output, 'xb', opener=lambda name, flags: os.open(name, flags, 0o600)) as f:
            f.write(data)
    except (ValueError, OSError) as exc:
        p.exit(1, f'{exc}\n')
    print(json.dumps(stats))


if __name__ == '__main__':
    main()
