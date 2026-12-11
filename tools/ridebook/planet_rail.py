#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Make a reusable passenger-rail GTFS from an ordered Nigiri planet directory or ZIP64 archive."""
import argparse
from array import array
from collections import Counter
from contextlib import contextmanager, ExitStack
import csv
import hashlib
import io
import json
from pathlib import Path
import re
import resource
import sys
import tempfile
import time
from zipfile import ZipFile

from planet_link_budget import first_key, key
from rail_modes import EXTRA, source_policy

BLOCK = 512 * 1024
MAX_LINE = 1024 * 1024
TRIP_HEAD = (b'route_id', b'service_id', b'trip_id')
CALL_HEAD = (b'trip_id', b'arrival_time', b'departure_time', b'stop_id', b'stop_sequence')
# Shape IDs occupy one contiguous group in first-use order. A block can split that group.
SHAPE_GROUP = re.compile(rb'([^,\r\n]+),[^\n]*\n(?:\1,[^\n]*\n)*')


def uint(s):
    if not s.isascii() or not s.isdigit() or (len(s) > 1 and s[:1] in ('0', b'0')):
        raise ValueError(f'Expected a numeric Nigiri ID: {s!r}')
    n = int(s)
    if n >= 1 << 32:
        raise ValueError('ID exceeds the Nigiri index width')
    return n


class Ids:
    """One bit per numeric ID in occupied 4096-ID blocks; no trip or call table in RAM."""
    def __init__(self):
        self.pages = {}
        self.n = 0

    def add(self, i):
        k, j = i >> 12, (i >> 3) & 511
        p = self.pages.get(k)
        if p is None:
            self.pages[k] = p = bytearray(512)
        mask = 1 << (i & 7)
        if p[j] & mask:
            return False
        p[j] |= mask
        self.n += 1
        return True

    def __contains__(self, i):
        p = self.pages.get(i >> 12)
        return p is not None and bool(p[(i >> 3) & 511] & (1 << (i & 7)))


class Routes:
    def __init__(self):
        self.pages = {}
        self.counts = Counter()

    def add(self, i, mode):
        if not 0 <= mode < 65535:
            raise ValueError('Invalid route_type')
        k = i >> 12
        if k not in self.pages:
            self.pages[k] = array('H', [65535]) * 4096
        if self.pages[k][i & 4095] != 65535:
            raise ValueError(f'Duplicate route {i}')
        self.pages[k][i & 4095] = mode
        self.counts[mode] += 1

    def get(self, i):
        p = self.pages.get(i >> 12)
        if p is None or p[i & 4095] == 65535:
            raise ValueError(f'Trip references missing route {i}')
        return p[i & 4095]


class Source:
    def __init__(self, path, stack):
        self.path = path
        self.zip = None if path.is_dir() else stack.enter_context(ZipFile(path))
        names = self.zip.namelist() if self.zip is not None else [p.name for p in path.iterdir() if p.is_file()]
        if len(set(names)) != len(names):
            raise ValueError('Duplicate ZIP member')
        self.names = {n for n in names if '/' not in n and n.endswith('.txt')}
        required = {'agency.txt', 'routes.txt', 'trips.txt', 'stop_times.txt', 'stops.txt'}
        if required - self.names or not {'calendar.txt', 'calendar_dates.txt'} & self.names:
            raise ValueError('Supply a Nigiri export with its tables at the root')
        if 'frequencies.txt' in self.names:
            raise ValueError('Use the Nigiri export with expanded frequency trips')

    def size(self, n):
        return self.zip.getinfo(n).file_size if self.zip is not None else (self.path/n).stat().st_size

    def raw(self, n):
        if self.zip is not None:
            return io.BufferedReader(self.zip.open(n), 128 * 1024)
        return (self.path/n).open('rb', buffering=32 * 1024)

    @contextmanager
    def table(self, n):
        with io.TextIOWrapper(self.raw(n), encoding='utf-8-sig', newline='') as f:
            rows = csv.reader(f, strict=True)
            head = next(rows)
            if len(set(head)) != len(head):
                raise ValueError(f'Duplicate column in {n}')
            yield head, rows


def header(f):
    b = f.readline(4097)
    if len(b) > 4096 or not b.endswith(b'\n'):
        raise ValueError('Missing Nigiri table header')
    return tuple(b.removeprefix(b'\xef\xbb\xbf').rstrip(b'\r\n').split(b','))


def block(f):
    data = f.read(BLOCK)
    if data and not data.endswith(b'\n'):
        tail = f.readline(MAX_LINE + 1)
        if len(tail) > MAX_LINE:
            raise ValueError('Oversize Nigiri row')
        data += tail
        if not data.endswith(b'\n'):
            data += b'\n'
    return data


class Calls:
    """Join sorted numeric (transport, section) keys; select full call groups including end stops."""
    def __init__(self, f, size, seek, columns, shapes):
        self.f, self.size, self.seek = f, size, seek
        self.data, self.at = b'', 0
        self.drop_shape = b'shape_dist_traveled' in columns and not shapes
        if columns[:5] != CALL_HEAD or not {b'pickup_type', b'drop_off_type'} <= set(columns):
            raise ValueError('Expected the ordered Nigiri stop_times layout')
        if b'shape_dist_traveled' in columns and columns[-1] != b'shape_dist_traveled':
            raise ValueError('Expected final Nigiri shape_dist_traveled field')
        self.range_seeks = self.stream_skip_bytes = 0

    def load(self):
        self.data = block(self.f)
        self.at = 0
        return bool(self.data)

    def locate(self, tid, want):
        prefix = tid + b','
        if self.at == len(self.data):
            self.load()
        while self.data and not self.data.startswith(prefix, self.at):
            # One physical line per CSV row in this exporter, even for quoted headsigns.
            last = self.data.rfind(b'\n', 0, len(self.data)-1) + 1
            if key(self.data[last:self.data.index(b',', last)]) >= want:
                offset = self.data.find(b'\n' + prefix, self.at)
                if offset < 0:
                    break
                self.at = offset + 1
                return prefix
            if self.seek:
                pos = first_key(self.f, self.f.tell(), self.size, want)
                self.f.seek(pos)
                self.range_seeks += 1
            else:
                self.stream_skip_bytes += len(self.data) - self.at
            self.load()
        if not self.data or not self.data.startswith(prefix, self.at):
            raise ValueError('Missing or unordered call group for ' + tid.decode())
        return prefix

    def copy(self, tid, want, output, stops):
        prefix = self.locate(tid, want)
        n = 0
        while self.data.startswith(prefix, self.at):
            end = self.data.index(b'\n', self.at) + 1
            row = self.data[self.at:end]
            _, arr, dep, stop, seq, _ = row.split(b',', 5)
            if not arr or not dep or int(seq) != n:
                raise ValueError(f'Incomplete call sequence {tid!r} at {n}')
            stops.add(uint(stop))
            output.write(row.rsplit(b',', 1)[0] + b'\n' if self.drop_shape else row)
            n += 1
            self.at = end
            if self.at == len(self.data) and not self.load():
                break
        if n < 2:
            raise ValueError(f'Short rail section {tid!r}')
        return n


def text_out(path, head, stack):
    f = stack.enter_context(path.open('w', encoding='utf-8', newline=''))
    writer = csv.writer(f, lineterminator='\n')
    writer.writerow(head)
    return writer


def shape_rows(src, stage, wanted):
    seen = set()
    last, total, points = None, 0, 0
    with src.raw('shapes.txt') as f, (stage/'shapes.txt').open('wb') as out:
        head = header(f)
        if head[:4] != (b'shape_id', b'shape_pt_lat', b'shape_pt_lon', b'shape_pt_sequence'):
            raise ValueError('Expected the Nigiri shapes layout')
        out.write(b','.join(head) + b'\n')
        while data := block(f):
            at = 0
            while at < len(data):
                m = SHAPE_GROUP.match(data, at)
                if not m:
                    raise ValueError('Invalid Nigiri shape row')
                ident = m[1]
                if ident != last:
                    if last in wanted and points < 2:
                        raise ValueError('Short rail geometry')
                    if ident in wanted:
                        if ident in seen:
                            raise ValueError('Non-contiguous rail geometry')
                        seen.add(ident)
                    last, points = ident, 0
                end = m.end()
                if ident in wanted:
                    chunk = memoryview(data)[at:end]
                    # A missing or duplicate middle vertex can change the routed path.
                    start = points
                    for line in data[at:end].splitlines():
                        if int(line.split(b',', 4)[3]) != points:
                            raise ValueError('Incomplete rail geometry')
                        points += 1
                    total += points - start
                    out.write(chunk)
                at = end
    if seen != wanted or (last in wanted and points < 2):
        raise ValueError('Missing rail geometry referenced by trips')
    return total


def cut(src, stage, allowed, shapes, forward, progress):
    def notice(msg):
        if progress:
            print(msg, file=sys.stderr, flush=True)

    notice('Reading published route types')
    types = Routes()
    with src.table('routes.txt') as (h, rr):
        i, t = map(h.index, ('route_id', 'route_type'))
        for row in rr:
            types.add(uint(row[i]), int(row[t]))
    routes, services, stops = Ids(), Ids(), Ids()
    trip_types = Counter()
    geometry = set()
    trip_rows = calls = rail_with_shape = longest = 0
    notice('Selecting complete trips and stop times')
    with src.raw('trips.txt') as trips, src.raw('stop_times.txt') as times, \
            (stage/'trips.txt').open('wb', buffering=1<<20) as tr, \
            (stage/'stop_times.txt').open('wb', buffering=1<<20) as st:
        th, ch = header(trips), header(times)
        has_shape = b'shape_id' in th
        if th[:3] != TRIP_HEAD or th[-(1+has_shape)] != b'block_id' or (has_shape and th[-1] != b'shape_id'):
            raise ValueError('Expected Nigiri trip, block and shape columns')
        if shapes and (not has_shape or 'shapes.txt' not in src.names):
            raise ValueError('Supply a shaped Nigiri export for --shapes')
        reader = Calls(times, src.size('stop_times.txt'), not forward and src.zip is None, ch, shapes)
        tr.write(b','.join(th[:-1] if has_shape and not shapes else th) + b'\n')
        st.write(b','.join(ch[:-1] if reader.drop_shape else ch) + b'\n')
        previous = None
        for line in trips:
            rid = uint(line[:line.index(b',')])
            mode = types.get(rid)
            trip_types[mode] += 1
            if mode not in allowed:
                continue
            _, sid, tid, _ = line.split(b',', 3)
            vehicle, sep, section = tid.partition(b'_')
            order = (uint(vehicle), uint(section) if sep else 0)
            tail = line.rstrip(b'\r\n').rsplit(b',', 1 + has_shape)
            if tail[1] != (vehicle if sep else b'') or (previous is not None and order <= previous):
                raise ValueError(f'Expected ordered Nigiri transport and section keys: {tid!r}')
            previous = order
            routes.add(rid)
            services.add(uint(sid))
            if has_shape and tail[2]:
                rail_with_shape += 1
                if shapes:
                    geometry.add(tail[2])
            tr.write(line.rsplit(b',', 1)[0] + b'\n' if has_shape and not shapes else line)
            count = reader.copy(tid, order, st, stops)
            calls += count
            longest = max(longest, count)
            trip_rows += 1
            if progress and trip_rows % 500000 == 0:
                notice(f'  {trip_rows:,} rail sections, {calls:,} calls')
        # ZipExtFile checks CRC at end of member. Consume its tail in chunks.
        if src.zip is not None:
            while times.read(BLOCK):
                pass
    if not trip_rows:
        raise ValueError('No matching train sections')
    rows_out = {'trips.txt': trip_rows, 'stop_times.txt': calls}
    notice('Checking station, agency and service references')
    parents = set()
    def related_stops(h):
        return tuple(h.index(k) for k in ('stop_id', 'location_type', 'parent_station'))

    with src.table('stops.txt') as (h, rr):
        i, t, p = related_stops(h)
        for row in rr:
            if row[t] in ('', '0') and uint(row[i]) in stops and row[p]:
                parents.add(row[p])
    with src.table('stops.txt') as (h, rr), ExitStack() as stack:
        i, t, p = related_stops(h)
        out = text_out(stage/'stops.txt', h, stack)
        found, families = Ids(), set()
        for row in rr:
            if row[i] in parents:
                if row[t] != '1' or row[p] or row[i] in families:
                    raise ValueError('Invalid rail station parent: ' + row[i])
                families.add(row[i])
            elif row[t] in ('', '0') and uint(row[i]) in stops:
                if not found.add(uint(row[i])):
                    raise ValueError('Duplicate rail platform: ' + row[i])
            else:
                continue
            out.writerow(row)
        if found.n != stops.n or families != parents:
            raise ValueError('Missing rail platform or parent station')
        rows_out['stops.txt'] = found.n + len(families)

    agencies = set()
    with src.table('routes.txt') as (h, rr), ExitStack() as stack:
        i, a = map(h.index, ('route_id', 'agency_id'))
        out = text_out(stage/'routes.txt', h, stack)
        for row in rr:
            if uint(row[i]) in routes:
                out.writerow(row)
                agencies.add(row[a])
    rows_out['routes.txt'] = routes.n
    with src.table('agency.txt') as (h, rr), ExitStack() as stack:
        i, z = map(h.index, ('agency_id', 'agency_timezone'))
        out = text_out(stage/'agency.txt', h, stack)
        found = set()
        for row in rr:
            if row[i] in agencies:
                if row[z] not in ('UTC', 'Etc/UTC') or row[i] in found:
                    raise ValueError('Expected distinct agencies on the Nigiri UTC clock')
                out.writerow(row)
                found.add(row[i])
        if found != agencies:
            raise ValueError('Missing rail agency')
    rows_out['agency.txt'] = len(agencies)

    dated = Ids()
    for name in ('calendar.txt', 'calendar_dates.txt', 'attributions.txt', 'feed_info.txt'):
        if name not in src.names:
            continue
        with src.table(name) as (h, rr), ExitStack() as stack:
            out = text_out(stage/name, h, stack)
            total = 0
            for row in rr:
                if name.startswith('calendar'):
                    service = uint(row[h.index('service_id')])
                    if service not in services:
                        continue
                    if name == 'calendar.txt' and service in dated:
                        raise ValueError('Duplicate base calendar')
                    if name == 'calendar_dates.txt' and row[h.index('exception_type')] not in ('1', '2'):
                        raise ValueError('Invalid service exception')
                    dated.add(service)
                elif name == 'attributions.txt':
                    route = row[h.index('route_id')]
                    if route and uint(route) not in routes:
                        continue
                total += 1
                out.writerow(row)
            rows_out[name] = total
    if dated.n != services.n:
        raise ValueError('Missing rail service calendar')
    if shapes and 'shapes.txt' in src.names:
        notice('Streaming referenced rail geometry')
        rows_out['shapes.txt'] = shape_rows(src, stage, geometry)
    return dict(rows=rows_out, route_type_routes=dict(sorted(types.counts.items())),
                route_type_trips=dict(sorted(trip_types.items())), platforms=stops.n, station_parents=len(parents),
                service_ids=services.n, sections_with_shape=rail_with_shape, shapes_copied=len(geometry),
                max_calls_per_section=longest), dict(range_seeks=reader.range_seeks, forward_skipped_bytes=reader.stream_skip_bytes)


def build(path, output, edition, also=(), shapes=False, forward=False, progress=False):
    if not re.fullmatch('[a-fA-F0-9]{64}', edition):
        raise ValueError('Supply the SHA-256 of the immutable source edition manifest')
    if output.exists() or output.is_symlink() or (path.is_dir() and path.resolve() in output.resolve().parents):
        raise ValueError('Choose a new directory outside the source')
    output.parent.mkdir(exist_ok=True, parents=True)
    start = time.monotonic()
    allowed = source_policy(path, edition, also)
    with ExitStack() as stack, tempfile.TemporaryDirectory(prefix='.planet-rail-', dir=output.parent) as tmp:
        src = Source(path, stack)
        stage = Path(tmp)/'ready'
        stage.mkdir()
        counts, access = cut(src, stage, allowed, shapes, forward, progress)
        files = {}
        for file in sorted(stage.iterdir()):
            with file.open('rb') as f:
                files[file.name] = dict(bytes=file.stat().st_size, sha256=hashlib.file_digest(f, 'sha256').hexdigest())
        manifest = dict(format='nigiri-rail-gtfs-v1', edition=edition.lower(), route_types=sorted(allowed),
                        geometry=shapes, counts=counts, files=files)
        (stage/'rail-manifest.json').write_text(json.dumps(manifest, indent=2, sort_keys=True)+'\n')
        source_bytes = {n:src.size(n) for n in sorted(src.names)}
        if output.exists():
            raise ValueError('Output appeared during build')
        stage.rename(output)
    return dict(**manifest, access='forward' if forward or src.zip is not None else 'range',
                source_bytes=source_bytes, **access, gtfs_bytes=sum(v['bytes'] for v in files.values()),
                wall_seconds=round(time.monotonic()-start, 2), peak_rss_kib=resource.getrusage(resource.RUSAGE_SELF).ru_maxrss)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('source', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('--edition', required=True, help='SHA-256 of the source release manifest')
    p.add_argument('--also', action='append', choices=sorted(EXTRA), default=[])
    p.add_argument('--shapes', action='store_true', help='also copy the referenced geometry and stop distances')
    p.add_argument('--forward', action='store_true', help='use the ZIP forward-only join on a directory')
    p.add_argument('--progress', action='store_true')
    a = p.parse_args()
    print(json.dumps(build(a.source, a.output, a.edition, a.also, a.shapes, a.forward, a.progress), indent=2))
