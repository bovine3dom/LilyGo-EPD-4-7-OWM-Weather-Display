#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare every dated RNS2 run and passenger call with the regional Nigiri export."""
import argparse
import csv
from datetime import date, timedelta
import gzip
import json
from pathlib import Path
import struct
from zlib import crc32

PAGE = 4096
HEAD = struct.Struct('<4sHH32s4i2i3I3i4I')
EPOCH = date(1970, 1, 1)


def calendar(src, services, start, days):
    # Independent calendar: walk each active interval in civil days, then apply exceptions.
    active = dict.fromkeys(services, 0)
    def rows(name):
        p = src / (name + '.txt')
        if p.exists():
            with p.open(encoding='utf-8-sig', newline='') as f:
                yield from csv.DictReader(f)
    weekdays = 'monday tuesday wednesday thursday friday saturday sunday'.split()
    def ordinal(key):
        return (date.fromisoformat(key) - EPOCH).days - start
    for row in rows('calendar'):
        k = int(row['service_id'])
        if k not in active:
            continue
        a, b = max(0, ordinal(row['start_date'])), min(days, ordinal(row['end_date'])+1)
        active[k] = sum(1 << i for i in range(a, b) if row[weekdays[(start+i+3) % 7]] == '1')
    for row in rows('calendar_dates'):
        k, i = int(row['service_id']), ordinal(row['date'])
        if k in active and 0 <= i < days:
            if row['exception_type'] == '1':
                active[k] |= 1 << i
            else:
                assert row['exception_type'] == '2'
                active[k] &= ~(1 << i)
    return active


def check(region, path):
    meta = json.loads((region/'region.json').read_text())
    with path.open('rb') as f:
        header = f.read(PAGE)
    seed = crc32(header[:-4])
    assert struct.unpack_from('<I', header, PAGE-4)[0] == seed
    magic, version, count, edition, *fields = HEAD.unpack_from(header)
    assert (magic, version, count, edition.hex()) == (b'RNS2', 2, 9, meta['edition'])
    first, last, start, days, _, _, masks = fields[-7:]
    assert fields[:4] == meta['box']
    tables = [struct.unpack_from('<IIHH', header, HEAD.size+12*i) for i in range(count)]
    def pages(table):
        page, total, width, cap = tables[table]
        assert cap == 4080//width
        with path.open('rb') as f:
            f.seek(page*PAGE)
            while total:
                b = f.read(PAGE)
                assert len(b) == PAGE and crc32(b[:-4], seed) == struct.unpack_from('<I', b, PAGE-4)[0]
                used = min(total, cap)
                assert struct.unpack_from('<4sIHH', b) == (b'RNP1', page, table, used)
                yield b[12:12+used*width]
                page += 1
                total -= used
    def rows(table, fmt):
        record = struct.Struct(fmt)
        assert tables[table][2] == record.size
        for data in pages(table):
            yield from record.iter_unpack(data)
    active = calendar(region, meta['services'], start, days)
    bits = b''.join(pages(5))
    stride = (masks+7)//8
    assert len(bits) == days*stride
    names = b''.join(pages(8))
    def label(i):
        return names[i+1:i+1+names[i]].decode()
    def display(text):
        b = (' '.join(text.split()) or '?').encode()
        return b.decode() if len(b) <= 95 else b[:92].decode('utf-8', 'ignore')+'…'
    with gzip.open(region/'places.json.gz') as f:
        places = json.load(f)
    sites = {}
    for i, (key, name, *_) in enumerate(rows(2, '<6I')):
        code = str(key//2) + ('_station' if key % 2 else '')
        assert display(places['names'][code]) == label(name)
        sites[code] = i
    platform = {int(p): sites[k] for p, (k, _, _) in places['platforms'].items()}
    assert len(sites) == len(places['names'])
    runs, calls = rows(6, '<IIIHHHH'), rows(7, '<IIIIB3x')
    verified, cache = {}, {}
    total = excluded = checked = skipped = inferred = 0
    with gzip.open(region/'runs.jsonl.gz', 'rt') as f:
        for line in f:
            vehicle, section, service, stops = json.loads(line)
            if not active[service]:
                excluded += 1
                skipped += len(stops)
                continue
            v, s, offset, part, n, slot, flags = next(runs)
            assert (v, s, offset, part, n, flags) == (vehicle, service, checked, section, len(stops), 0), (vehicle, section)
            assert slot < masks
            if slot not in verified:
                verified[slot] = sum(1 << i for i in range(days) if bits[stride*i+slot//8] & (1 << (slot % 8)))
            assert verified[slot] == active[service], (v, s)
            for seq, (place, arr, dep, flags, name) in enumerate(stops):
                p, a, d, k, fl = next(calls)
                if k not in cache:
                    cache[k] = label(k)
                assert (p, d, fl) == (platform[place], dep, flags), (v, part, checked)
                # The reader reserves a dwell only for intermediate passenger
                # calls with an equal arrival and departure in the source.
                dwell = dep-arr
                if not dwell and 0 < seq < n-1 and flags % 16 in (0, 1, 4):
                    interval = dep-stops[seq-1][2]
                    assert interval >= 0, (v, part, checked)
                    dwell = min(interval//2, 30)
                    inferred += int(dwell > 0)
                assert d-a == dwell, (v, part, checked, a, arr, dep, flags)
                assert cache[k] == name or cache[k] == display(name), (v, name, cache[k])
                checked += 1
            total += 1
    assert next(runs, None) is None and next(calls, None) is None
    assert total + excluded == meta['runs'] and checked + skipped == meta['calls']
    day = lambda i: (EPOCH + timedelta(days=i)).isoformat()
    return dict(edition=edition.hex(), first=day(first), last=day(last), runs=total, calls=checked,
                inferred_arrivals=inferred, calendar_patterns=len(verified),
                outside_calendar_runs=excluded, outside_calendar_calls=skipped)


if __name__ == '__main__':
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('region', type=Path)
    args.add_argument('card', type=Path)
    a = args.parse_args()
    print(json.dumps(check(a.region, a.card), indent=2))
