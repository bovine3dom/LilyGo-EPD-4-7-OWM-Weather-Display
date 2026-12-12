#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Separate GP and GL reception in a local ride. Report relative signal changes and anonymous totals."""
import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass
from datetime import date
import json
from pathlib import Path
from statistics import median
import struct

from acquisition import load, segments
from decode_flight import ROW
from rail_shadows import Detector, report as rf_level
from raw_gnss import tick_delta
from tunnel_windows import ROOT, exposure, records, timetable, timeline


@dataclass(frozen=True)
class Channel:
    group: str
    sv: int
    az: int | None
    el: int | None
    power: int | None


def channels(rows):
    """Decode one snapshot. Reject a partial list before counting missing signals."""
    r = rows[0]
    if not (r.flags == 1 and 1 <= r.listed <= min(r.view, 39) and r.view <= 128 and
            len(rows) == r.systems == (r.listed+12)//13):
        raise ValueError('incomplete sky record')
    result = {}
    for i, part in enumerate(rows):
        if (part.kind != 16 or part.sigma_m != i or
                any(getattr(r, k) != getattr(part, k) for k in ('boot', 'ms', 'utc', 'flags', 'listed', 'view', 'systems'))):
            raise ValueError('inconsistent sky fragments')
        data = ROW.pack(*part)
        for j in range(min(13, r.listed-13*i)):
            word, = struct.unpack_from('<I', data, 16+4*j)
            sv, az, el, cn = word & 255, (word >> 8) & 511, (word >> 17) & 127, (word >> 24) & 127
            group = 'GL' if word >> 31 else 'GP'
            if (not sv or (group, sv) in result or (cn > 99 and cn != 127) or
                    not ((az <= 360 and 0 < el <= 90) or (az == 361 and el == 0))):
                raise ValueError('invalid satellite report')
            result[group, sv] = Channel(group, sv, az if el else None, el or None, cn if cn != 127 else None)
    return result


def snapshots(segment, counts):
    parts = defaultdict(list)
    for r in segment.rows:
        if r.kind == 16:
            parts[r.ms].append(r)
    for tick, items in parts.items():
        try:
            values = channels(items)
        except ValueError:
            counts['invalid_or_partial'] += 1
            continue
        counts['snapshots'] += 1
        counts['omitted_vehicles'] += items[0].view-len(values)
        yield segment.elapsed(tick), values


def channel_stats(runs):
    counts, stats = Counter(), defaultdict(Counter)
    for s in runs:
        last, old = None, {}
        for t, values in snapshots(s, counts):
            for key, c in values.items():
                group = stats[c.group]
                group['listed'] += 1
                group['with_angle'] += c.el is not None
                group['blank'] += c.power is None
                group['zero'] += c.power == 0
                group['at25'] += (c.power or 0) >= 25
                if last is not None and 25 <= t-last <= 45 and key in old and (old[key].power or 0) >= 25:
                    group['repeat_after_strong'] += 1
                    group['still_strong'] += (c.power or 0) >= 25
                    group['identical_after_strong'] += c == old[key]
            last, old = t, values
    return dict(counts=counts, by_talker=stats)


@dataclass(frozen=True)
class Sample:
    t: float
    utc: float | None
    gp: int
    gl: int
    total: int
    strong: int
    quality: int
    gp25: int | None = None
    gl25: int | None = None

    def valid(self, groups, listed):
        # Both talkers must have a fresh report. GN-only data cannot distinguish the two.
        if not (groups & 3 == 3 and 0 <= self.strong <= self.total <= listed <= 128 and
                0 <= self.gp and 0 <= self.gl and self.gp+self.gl <= self.total):
            return False
        if groups & 63 == 3 and self.gp+self.gl != self.total:
            return False
        if self.gp25 is None:
            return True
        return (0 <= self.gp25 <= self.gp and 0 <= self.gl25 <= self.gl and
                0 <= self.strong-self.gp25-self.gl25 <= self.total-self.gp-self.gl)


def split(r, t):
    if r.kind != 2 or r.receiver_tod_ms == 0xffffffff:
        return None
    gp, gl, a, b = r.receiver_tod_ms.to_bytes(4, 'little')
    s = Sample(t, r.utc or None, gp, gl, r.signals, r.good_signals, r.quality, a, b)
    return s if s.valid(r.systems, r.listed) else None


def device(runs, counts):
    for segment in runs:
        group = []
        for r in segment.rows:
            if r.kind not in (2, 12):
                continue
            s = split(r, segment.elapsed(r.ms))
            if r.kind == 2 and s is None:
                counts['legacy' if r.receiver_tod_ms == 0xffffffff else 'missing_or_invalid_split'] += 1
            if group and (s is None or not 0 < s.t-group[-1].t <= 16):
                yield group
                group = []
            if s:
                group.append(s)
        if group:
            yield group


def serial(path, counts):
    """Use the host clock only for comparisons with an external timetable."""
    group = []
    previous = None
    for utc, line in records(path):
        if line.startswith(('POWER boot=', 'POWER light sleep', 'GNSS supply requested=0', 'GPS source=', 'RFBOOT uart-open')):
            if group:
                yield group
            group, previous = [], None
        if not line.startswith('RF ms='):
            continue
        fields = dict(v.split('=', 1) for v in line.split() if '=' in v)
        try:
            tick, listed, gp, gl, n, strong, q = (int(fields[k]) for k in ('ms','listed','gp','gl','cn','ge25','q'))
            dt = tick_delta(tick, previous)/1000 if previous is not None else 0
            if group and (not 0 < dt <= 16 or abs(utc-group[-1].utc-dt) > 12):
                yield group
                group = []
            s = Sample(group[-1].t+dt if group else 0, utc, gp, gl, n, strong, q)
            if not s.valid(int(fields['groups'], 16), listed):
                raise ValueError('missing constellation')
        except (KeyError, ValueError):
            if group:
                yield group
            counts['missing_or_invalid_split'] += 1
            group, previous = [], None
            continue
        group.append(s)
        previous = tick
    if group:
        yield group


def level(s, method):
    if method == 'combined':
        return rf_level(dict(groups='03', listed=s.total, cn=s.total, ge25=s.strong, q=s.quality))
    return 'weak' if (s.gp if method == 'GP' else s.gl) == 0 else 'strong'


def losses(samples, method):
    """Keep the original detector timings. Change only the observable that drives the detector."""
    detector = Detector(max_step_ms=16000)
    for s in samples:
        event = detector.feed(s.t, round(s.t*1000), level(s, method))
        if event:
            yield event


def conditions(samples):
    return dict(samples=len(samples), gp_zero=sum(not s.gp for s in samples),
                gl_zero=sum(not s.gl for s in samples), both_zero=sum(not (s.gp or s.gl) for s in samples),
                combined_weak=sum(level(s, 'combined') == 'weak' for s in samples),
                gl_only_at25=sum(s.gp == 0 and s.gl == s.total and s.strong > 0 for s in samples),
                measured_gga=sum(1 <= s.quality <= 5 for s in samples))


def analyze(groups, spans=None, guard=90, stride=1, phase=0):
    by_state, fades, starts = defaultdict(list), defaultdict(list), []
    for group in groups:
        rows = group[phase::stride]
        if not rows:
            continue
        offsets = [s.utc-s.t for s in rows if s.utc is not None]
        zero = median(offsets) if offsets and max(offsets)-min(offsets) <= 12 else None
        for s in rows:
            state = 'all' if spans is None else 'untimed' if zero is None else exposure(spans, zero+s.t, guard)
            by_state[state].append(s)
        for method in ('combined','GP','GL'):
            fades[method].extend((round(e.exit[0]-e.entry[1], 1), round(e.exit[1]-e.entry[0], 1))
                                 for e in losses(rows, method))
        # Capture starts in poor reception have a left-censored loss. Keep openings separate from complete pairs.
        if not rows[0].gp:
            for i, s in enumerate(rows):
                if s.gp:
                    if s.t-rows[0].t >= 30:
                        fixes = [v.t for v in rows[i:] if 1 <= v.quality <= 5]
                        starts.append(dict(initial_gp_zero_s=round(s.t-rows[0].t, 1),
                                           next_measured_gga_s=round(fixes[0]-s.t, 1) if fixes else None))
                    break
    return dict(reception={k: conditions(v) for k,v in by_state.items()}, complete_loss_bounds_s=fades,
                initial_recoveries=starts)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--serial', action='store_true', help='use local RF serial JSONL')
    parser.add_argument('--from-slot', type=int, default=0)
    parser.add_argument('--day', type=date.fromisoformat)
    parser.add_argument('--service')
    parser.add_argument('--line', action='append', default=[])
    parser.add_argument('--profile', type=Path, help='optional line_pace.py file for portal times')
    parser.add_argument('--delay-s', type=int, default=0)
    parser.add_argument('--guard-s', type=int, default=90)
    parser.add_argument('--halves', action='store_true', help='also test each sampling phase at half rate')
    a = parser.parse_args()
    if (a.serial and a.from_slot) or a.guard_s < 0 or bool(a.day) != bool(a.service) or ((a.line or a.delay_s or a.profile) and not a.day):
        parser.error('check slot, service, date and time options')
    pairs = None
    if a.day:
        from line_pace import reader
        pace = reader(ROOT/'travel.bin', a.profile) if a.profile else None
        pairs = timeline(timetable(ROOT/'travel.bin', ROOT/'swiss.bin', a.day, a.service, a.line, a.delay_s, pace))
        if not pairs:
            parser.error('check the service and its date')
    counts = Counter()
    result = dict(skipped=counts)
    if a.serial:
        groups = list(serial(a.capture, counts))
    else:
        runs = list(segments(load(a.capture), a.from_slot))
        groups = list(device(runs, counts))
        result['vehicles'] = channel_stats(runs)
    result['blocks'] = len(groups)
    result['full'] = analyze(groups, pairs, a.guard_s)
    if a.halves:
        result['half_rate'] = [analyze(groups, pairs, a.guard_s, 2, i) for i in range(2)]
    print(json.dumps(result, indent=2, allow_nan=False))


if __name__ == '__main__':
    main()
