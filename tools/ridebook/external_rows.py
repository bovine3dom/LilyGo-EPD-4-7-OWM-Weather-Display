# SPDX-License-Identifier: GPL-3.0-only
"""Bound host scratch memory while assembling a paged regional timetable."""
from collections import Counter, defaultdict
from contextlib import closing, ExitStack
from heapq import merge
import struct

# station, arrival, departure, run, call index, calendar mask index
ENTRY = struct.Struct('<IIIIHH')
FAN_IN = 32


class DiskTable:
    def __init__(self, file):
        self.f = file
        self.n = 0

    def extend(self, row):
        self.f.write(row)
        self.n += len(row)

    def __len__(self):
        return self.n

    def rewind(self):
        self.f.seek(0)


class Postings:
    def __init__(self, scratch, limit):
        if not 1 <= limit <= 1000000:
            raise ValueError('Choose a sort buffer of 1 to 1000000 posting rows')
        self.root, self.limit = scratch, limit
        self.counts = Counter()
        self.by_site = defaultdict(list)
        self.buf, self.parts = [], []
        self.spills = self.serial = self.peak_bytes = 0

    def measure(self):
        if self.root is not None:
            self.peak_bytes = max(self.peak_bytes, sum(p.stat().st_size for p in self.root.iterdir()))

    def add(self, site, a, d, run, call, mask):
        self.counts[site] += 1
        if self.root is None:
            self.by_site[site].append((a, d, run, call, mask))
        else:
            self.buf.append((site, a, d, run, call, mask))
            if len(self.buf) >= self.limit:
                self.flush()

    def save(self, rows):
        path = self.root/f'sort-{self.serial:06d}'
        self.serial += 1
        with path.open('wb', buffering=128*1024) as f:
            for r in rows:
                f.write(ENTRY.pack(*r))
        return path

    def flush(self):
        if self.buf:
            self.buf.sort()
            self.parts.append(self.save(self.buf))
            self.spills += 1
            self.buf.clear()

    @staticmethod
    def rows(file):
        while b := file.read(ENTRY.size*2048):
            yield from ENTRY.iter_unpack(b)

    def merged(self, paths):
        with ExitStack() as stack:
            yield from merge(*(self.rows(stack.enter_context(p.open('rb'))) for p in paths))

    def ordered(self):
        if self.root is None:
            for site in sorted(self.by_site):
                rows = self.by_site.pop(site)
                rows.sort()
                for r in rows:
                    yield (site, *r)
            return
        self.flush()
        self.measure()
        # At most FAN_IN input buffers and one output buffer per merge.
        while len(self.parts) > FAN_IN:
            next_parts = []
            for i in range(0, len(self.parts), FAN_IN):
                batch = self.parts[i:i+FAN_IN]
                if len(batch) == 1:
                    next_parts.extend(batch)
                    continue
                with closing(self.merged(batch)) as rows:
                    next_parts.append(self.save(rows))
                self.measure()
                for p in batch:
                    p.unlink()
            self.parts = next_parts
        yield from self.merged(self.parts)
        self.measure()
        for p in self.parts:
            p.unlink()
