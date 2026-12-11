#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compile scheduled service endpoints for the train picker. Keep through-trip endpoints across map cuts."""
import argparse
from collections import defaultdict
import csv
from dataclasses import dataclass, field
from datetime import datetime
import gzip
import io
import json
from pathlib import Path
import struct
import zlib
from zipfile import ZipFile
from clip import ROOT, table
from bundle import call_flags, digest
from field_book import DIR, MILANO_IDS, TZ, uid
from field_services import DATES
from gtfs_ends import observe, ends
from national import display

HEAD = struct.Struct('<4s5I')          # tables, run refs, endpoint pairs, dated ranges, string bytes
INDEX = struct.Struct('<III')          # verified RDT CRC, first run ref, number of runs
PAIR = struct.Struct('<4H')            # name offset, minutes before section / name offset, minutes after
SPAN = struct.Struct('<IIH')           # inclusive service dates, pair ref (high bit terminates the list)
FLAG = 0x8000
UNKNOWN = 0xffff


def name(s):
    return display(s.title() if s.isupper() else s)[:38]


@dataclass
class Run:
    label: str
    seq: tuple
    mask: int
    local: tuple
    source: dict = field(default_factory=lambda: defaultdict(int))
    supplement: dict = field(default_factory=lambda: defaultdict(int))


class Table:
    def __init__(self, title, raw):
        self.title = title
        magic, self.crc = struct.unpack_from('<4sI', raw)
        if magic not in (b'RDT1', b'RDT2') or zlib.crc32(raw[8:]) != self.crc: raise ValueError(title)
        nd, ns, nr, nc, nz = struct.unpack_from('<5H', raw, 24)
        year = magic == b'RDT2'; h = 38 if year else 34
        self.dates = [d for _, d in struct.iter_unpack('<II', raw[h:h+8*nd])]
        at = h+8*nd; masks = []
        if year:
            width = (nd+7)//8; count, = struct.unpack_from('<H', raw, 34)
            masks = [int.from_bytes(raw[i:i+width], 'little') for i in range(at, at+count*(width+12), width+12)]
            at += count*(width+12)
        ra = at+18*ns; ca = ra+13*nr; ta = ca+6*nc
        if ta+nz != len(raw): raise ValueError('Timetable size')
        text = lambda i: raw[ta+i:raw.index(0, ta+i)]
        st = [(k, text(n)) for k, _, _, _, n in struct.iter_unpack('<IiiiH', raw[at:ra])]
        calls = list(struct.iter_unpack('<BBHH', raw[ca:ta])); self.runs = []
        for mask, base, first, label, n in struct.iter_unpack('<IIHHB', raw[ra:ca]):
            part = calls[first:first+n]; seq = tuple((st[i][0], base+a, base+d, f) for i, f, a, d in part)
            self.runs.append(Run(text(label).decode('latin1'), seq, masks[mask] if year else mask, (st[part[0][0]][1], st[part[-1][0]][1])))


def field_tables(path):
    compressed = path.read_bytes(); raw = zlib.decompress(compressed[8:]); magic, n, width = struct.unpack_from('<4sHH', raw)
    if compressed[:4] != b'ZLB1' or len(raw) != int.from_bytes(compressed[4:8], 'little') or magic != b'JNY1' or width != DIR.size: raise ValueError(path)
    for i in range(n):
        title, *_, at, size, expected = DIR.unpack_from(raw, 8+i*width)
        data = zlib.decompress(raw[at:at+size]); assert len(data) == expected
        yield Table(title.partition(b'\0')[0].decode('latin1'), data)


def normalized(pair):
    return tuple((name(side[0]), side[1]//60) if side and name(side[0]) else None for side in pair)


def join_field(tables, directory):
    report = json.loads((directory/'field-services.json').read_bytes())['lines']
    providers = {display(k)[:31].decode('latin1'):v for k,v in report.items()}
    wanted = defaultdict(list)
    for t in tables:
        if t.dates != [int(d.strftime('%Y%m%d')) for d in DATES]: raise ValueError('Field edition dates')
        pub = providers[t.title]['source']
        for r in t.runs:
            wanted[pub, r.label, *r.seq[:2]].append(r)
            if t.title == 'Milano' and pub == 'CH' and r.label.startswith('EC '):
                wanted['Milano EC', r.label, *r.seq[:2]].append(r)
    def match(pub, label, seq, mask, pair, supplement=False):
        for i in range(len(seq)-1):
            for r in wanted.get((pub, label, seq[i], seq[i+1]), ()):
                if mask & r.mask and r.seq == seq[i:i+len(r.seq)]:
                    (r.supplement if supplement else r.source)[pair] |= mask & r.mask
    for p in sorted(directory.glob('calls-*.json.gz')):
        with gzip.open(p, 'rt') as f: src = json.load(f)
        pub = src['publisher']; ids = {k:uid(pub,k) for k in src['stations']}
        if 'ends' not in src: raise ValueError(f'Rebuild {p.name} with field_services.py')
        for (label, mask, seq), pair in zip(src['trips'], src['ends'], strict=True):
            label = display(label)[:31].decode('latin1')  # field_book.section uses the same public label width.
            pair = normalized(pair); calls = tuple((ids[v[0]], *v[1:]) if v else None for v in seq)
            match(pub, label, calls, mask, pair)
            if pub == 'IT' and label.startswith('EC '):
                aliases = tuple((int(MILANO_IDS[v[0]]), *v[1:]) if v and v[0] in MILANO_IDS else None for v in seq)
                match('Milano EC', label, aliases, mask, pair, True)


def original_ends(edition, feed, cache):
    # The annual oracle retains original trip IDs. Read boundary calls outside the clipped map as well.
    wanted = {r['src'] for r in edition['runs']}; sha = edition['meta']['source_sha256']
    path = cache/('picker-ends-'+sha+'.json')
    if path.exists():
        cached = json.loads(path.read_bytes())
        if wanted <= cached.keys(): return cached
    if digest(feed) != sha: raise ValueError(f'GTFS edition mismatch: {feed}')
    with ZipFile(feed) as z:
        stops = {r['stop_id']:r for r in table(z, 'stops')}
        names = {k:(stops.get(r.get('parent_station'), r).get('stop_name') or r['stop_name']) for k,r in stops.items()}
        limits = {}
        with z.open('stop_times.txt') as fd, io.TextIOWrapper(fd, encoding='utf-8-sig', newline='') as f:
            rows = csv.reader(f); head = next(rows)
            trip, seq, stop, arr, dep = map(head.index, ('trip_id','stop_sequence','stop_id','arrival_time','departure_time'))
            for row in rows:
                if row[trip] in wanted: observe(limits, row[trip], int(row[seq]), row[stop], row[arr], row[dep])
    out = {k:ends(limits.get(k), names) for k in sorted(wanted)}
    tmp = path.with_suffix('.tmp'); tmp.write_text(json.dumps(out, ensure_ascii=False)); tmp.replace(path)
    return out


def join_year(tables, books, schedule):
    for b in books:
        sealed = original_ends(b, schedule/b['meta']['source_file'], schedule)
        dates = [int(datetime.fromtimestamp(t+43200, TZ).strftime('%Y%m%d')) for t in b['days']]
        for t in tables:
            by = defaultdict(list)
            for r in t.runs: by[r.label, r.seq].append(r)
            indices = [(i, t.dates.index(d)) for i,d in enumerate(dates) if d in t.dates]
            masks = {}
            for row in b['runs']:
                old = row['mask']
                if old not in masks: masks[old] = sum((old>>i & 1)<<j for i,j in indices)
                mask = masks[old]
                if not mask: continue
                label = ' '.join(v for v in (row['line'],row['number']) if v)
                calls = tuple((int(k),a,d,call_flags(pk,dr,ap)) for k,a,d,pk,dr,ap in row['calls'])
                for r in by.get((label,calls), ()):
                    if mask & r.mask: r.source[normalized(sealed[row['src']])] |= mask & r.mask


def agree(pairs):
    if not pairs: return (None, None)
    def side(i):
        options = {p[i] for p in pairs}; return options.pop() if len(options) == 1 else None
    return side(0), side(1)


class Encoder:
    def __init__(self):
        self.strings = bytearray(b'\0'); self.names = {}; self.pairs = {(UNKNOWN,0,UNKNOWN,0):0}
        self.refs = []; self.spans = []; self.variants = {}; self.dirs = []
    def pair(self, endpoints, r):
        item = []
        for i, side in enumerate(endpoints):
            diff = (r.seq[0][2]//60-side[1] if i == 0 else side[1]-r.seq[-1][1]//60) if side else -1
            if not 0 <= diff <= 65534: item.extend((UNKNOWN,0)); continue
            n = side[0]; at = 0
            if n != r.local[i]:
                if n not in self.names:
                    self.names[n] = len(self.strings); self.strings.extend(n+b'\0')
                at = self.names[n]
            item.extend((at,diff))
        return self.pairs.setdefault(tuple(item),len(self.pairs))
    def add(self,t):
        self.dirs.append((t.crc,len(self.refs),len(t.runs))); full = 0; dated = 0
        for r in t.runs:
            spans = []; partial = False
            for i, date in enumerate(t.dates):
                bit = 1<<i
                if not r.mask & bit: continue
                choices = [p for p,mask in r.supplement.items() if mask & bit] or [p for p,mask in r.source.items() if mask & bit]
                ends = agree(choices); partial |= None in ends
                ref = self.pair(ends, r)
                if spans and ref == spans[-1][2]: spans[-1] = (spans[-1][0],date,ref)
                else: spans.append((date,date,ref))
            if not spans: raise ValueError('Run without a service date')
            if len(spans) == 1: self.refs.append(spans[0][2])
            else:
                key = tuple(spans); dated += 1
                if key not in self.variants:
                    self.variants[key] = len(self.spans); self.spans.extend(spans[:-1]); a,b,v = spans[-1]; self.spans.append((a,b,FLAG|v))
                self.refs.append(FLAG|self.variants[key])
            full += not partial
        print(f'{t.title}: {full}/{len(t.runs)} runs with both endpoints on every operating date; {dated} date variants.',flush=True)
    def encode(self):
        if len(self.pairs)>=FLAG or len(self.spans)>=FLAG or len(self.strings)>=UNKNOWN: raise ValueError('Endpoint index exceeded firmware format')
        return b''.join([HEAD.pack(b'SEN1',len(self.dirs),len(self.refs),len(self.pairs),len(self.spans),len(self.strings)),
                         *(INDEX.pack(*d) for d in self.dirs), struct.pack(f'<{len(self.refs)}H',*self.refs),
                         *(PAIR.pack(*p) for p in self.pairs), *(SPAN.pack(*p) for p in self.spans), self.strings])


def build(cache, app):
    tables = list(field_tables(app/'travel.bin')); join_field(tables, cache/'journey')
    year = Table('Annual pilot', (app/'year.bin').read_bytes())
    pilot = Table('Pilot fallback', (ROOT/'examples/field-atlas/zurich-chur/rides/corridor.rdt').read_bytes())
    schedule = cache/'schedule'; books = [json.loads((schedule/p).read_bytes()) for p in ('2026/oracle.json','full-2027/corridor.json')]
    join_year([year,pilot],books,schedule)
    out = Encoder()
    for t in [*tables,year,pilot]: out.add(t)
    raw = out.encode(); (app/'endpoints.bin').write_bytes(raw)
    print(f'{len(raw):,} bytes raw; {len(zlib.compress(raw,9)):,} bytes in flash; {len(out.pairs)} distinct endpoint pairs.')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__); p.add_argument('cache',type=Path); p.add_argument('--app',type=Path,default=ROOT/'firmware/atlas_pro')
    args = p.parse_args(); build(args.cache, args.app)
