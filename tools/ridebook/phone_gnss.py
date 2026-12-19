#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check a Rail Sidecar session. Compare raw timing and fixes during dated LilyGO outages."""
import argparse
from bisect import bisect_left
from collections import Counter, defaultdict
import json
from math import hypot, isfinite
import os
from pathlib import Path
from statistics import fmean, median
import sys
import warnings
import zlib

from card_ride import collect
from phone_link import AssistLog
from phone_sensors import SensorLog
from decode_flight import ROW, slots
from utc_windows import excluded, parse_with_windows
from flight_report import U32, adjacent, elapsed, stats, xy
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'field_atlas'))
from corridor import xy as project

WEEK_NS = 604800 * 10**9
GPS_EPOCH_MS = 315964800000
GPS, CODE_LOCK, TOW, MSEC_AMBIGUOUS = 1, 1, 8 | 16384, 16
MAX_BLOCK = 4 << 20


def checkpoints(stream):
    """Emit rows only after a complete member passes the gzip length and CRC checks."""
    block = bytearray()
    decoder = None
    data = b''
    while True:
        if not data:
            data = stream.read(65536)
            if not data:
                if decoder is not None:
                    yield None  # The writer lost power during the last append.
                return
        if decoder is None:
            decoder = zlib.decompressobj(31)
        block.extend(decoder.decompress(data, MAX_BLOCK + 1 - len(block)))
        if len(block) > MAX_BLOCK:
            raise ValueError('oversize checkpoint')
        data = decoder.unused_data
        if decoder.eof:
            if not block.endswith(b'\n'):
                raise ValueError('incomplete row in checkpoint')
            for line in block.splitlines():
                row = json.loads(line)
                if not isinstance(row, dict):
                    raise ValueError('expected a JSON object')
                yield row
            block.clear()
            decoder = None


def replay_rows(stream):
    """Read self-contained replay inputs up to the last verified checkpoint."""
    count = 0
    for row in checkpoints(stream):
        if row is None:
            if not count:
                raise ValueError('Interrupted phone log before the first complete checkpoint')
            warnings.warn(f'Interrupted phone log. Replaying {count} verified rows. The last checkpoint is incomplete.',
                          RuntimeWarning, stacklevel=2)
            return
        count += 1
        yield row


def gps_l1(raw):
    """One code pseudorange per GPS L1 SV. Clock bias and propagation errors remain."""
    clock = raw['clock']
    if not clock.get('fullBiasNs'):
        return []
    return _l1_signals(raw, clock['timeNs'] - clock['fullBiasNs'])


def _l1_signals(raw, rx):
    """Select one signal per SV. Keep integer nanoseconds until after subtraction."""
    best = {}
    for m in raw['signals']:
        sv, state = m['sv'], m['state']
        if (m['system'] != GPS or not 1 <= sv <= 32 or abs(m.get('hz', 0) - 1575420000) > 1000000
                or not state & CODE_LOCK or not state & TOW or state & MSEC_AMBIGUOUS
                or not 0 <= m['txNs'] < WEEK_NS or 'offsetNs' not in m or m['txSigmaNs'] < 0):
            continue
        if not isfinite(m['offsetNs']) or not isfinite(m['txSigmaNs']):
            continue
        if rx is None:
            if m.get('code') != 'C':
                continue
        else:
            travel = (rx - m['txNs']) % WEEK_NS + m['offsetNs'] - raw['clock'].get('biasNs', 0)
            if not 40000000 <= travel <= 150000000:
                continue
            m = dict(m, pseudorange_m=travel * 0.299792458)
        rank = (m['txSigmaNs'], -m.get('cn0', 0))
        if sv not in best or rank < best[sv][0]:
            best[sv] = rank, m
    return [best[sv][1] for sv in sorted(best)]


def relative_l1(raw, leap=None):
    """Recover simultaneous GPS L1 C/A differences when the receiver clock is unsolved.

    Return an approximate UTC label, the GPS week and signals with relative_m.
    The label is for joining logs only. Ranging uses each satellite's transmit
    time. No receiver time, assumed position or later fix enters a difference.
    """
    clock = raw['clock']
    seconds = clock.get('leapS') or leap
    if clock.get('fullBiasNs') or not seconds or not 1 <= seconds <= 64 or 'wallMs' not in raw:
        return None, None, []
    signals = _l1_signals(raw, None)
    if len(signals) < 2:
        return None, None, []
    ref = signals[0]
    # The wall clock identifies the week only. Allow for a few seconds of
    # phone clock drift. Approximate flight time is used only for the UTC label.
    wall = (raw['wallMs'] - GPS_EPOCH_MS + seconds*1000)*1000000
    week = (wall - ref['txNs'] + WEEK_NS//2)//WEEK_NS
    label = ref['txNs'] + week*WEEK_NS + 75000000 - round(ref['offsetNs'])
    if abs(wall-label) > 5000000000:
        return None, None, []
    result = []
    for m in signals:
        dt = (ref['txNs'] - m['txNs'] + WEEK_NS//2) % WEEK_NS - WEEK_NS//2
        # Android: measurement time = TimeNanos + TimeOffsetNanos.
        delta = dt + (m['offsetNs'] - ref['offsetNs'])
        if abs(delta) > 50000000:
            return None, None, []
        result.append(dict(m, relative_m=delta * .299792458))
    return GPS_EPOCH_MS + (label+500000)//1000000 - seconds*1000, week, result


def epoch_time(clock, last_fix, leap, receipt_ns=None):
    """Date a measurement with GNSS time, or a nearby fix on the same elapsed clock."""
    nearby = None
    if last_fix and 'elapsedNs' in clock:
        elapsed = clock['elapsedNs']
        delta = elapsed - last_fix['elapsedNs']
        # The request disables batching. Some receivers return a frozen elapsed clock.
        timely = receipt_ns is None or -100000000 <= receipt_ns - elapsed <= 5000000000
        if timely and abs(delta) <= 120 * 10**9:
            nearby = last_fix['utcMs'] + round(delta / 1e6)
    if clock.get('fullBiasNs'):
        seconds = clock.get('leapS')
        source = 'receiver'
        if not seconds or not 1 <= seconds <= 64:
            seconds, source = leap, 'supplied_leap'
        ms, rem = divmod(clock['timeNs'] - clock['fullBiasNs'], 1000000)
        gps = GPS_EPOCH_MS + ms + round((rem - clock.get('biasNs', 0)) / 1e6)
        if seconds:
            utc = gps - 1000 * seconds
            if nearby is not None and abs(utc - nearby) > 2000:
                return None, 'clock_conflict'
            return utc, source
        if nearby is not None and not -2000 <= gps - nearby <= 66000:
            return None, 'clock_conflict'
    if nearby is not None:
        return nearby, 'nearby_fix'
    return None, 'undated'


def read_session(stream, leap=None, epochs=None, windows=(), link=None):
    if link is None:
        link = AssistLog()
    sensors = SensorLog(windows)
    counts, clocks, systems = Counter(), Counter(), Counter()
    fixes, raw_times, pair_times = {}, set(), set()
    seen = set()
    started = end = last_data = last_fix = reset = None
    max_gap = 0
    for row in checkpoints(stream):
        if row is None:
            counts['torn_tail'] += 1
            continue
        kind, now = row['type'], row['bootNs']
        if started is None:
            if kind != 'start' or row.get('schema') != 1:
                raise ValueError('expected a Rail Sidecar schema 1 session')
            started = last_data = now
        elif kind == 'start' or counts['stop']:
            raise ValueError('supply one recording at a time')
        end = now
        counts[kind] += 1
        link.observe(row)
        sensors.observe(row)
        if kind == 'fix' and not row['mock'] and row['utcMs'] > 0:
            last_fix = row
            if not excluded(windows, row['utcMs']):
                fixes[row['utcMs']] = row
        if kind != 'raw':
            continue
        clock, signals = row['clock'], row['signals']
        serial = clock['discontinuities']
        counts['resets'] += reset is not None and serial != reset
        reset = serial
        if not signals:
            continue
        counts['nonempty'] += 1
        key = serial, clock['timeNs']
        if key in seen:
            continue
        seen.add(key)
        max_gap = max(max_gap, now - last_data)
        last_data = now
        systems.update(m['system'] for m in signals)
        counts['adr_valid'] += sum(m['adrState'] & 7 == 1 for m in signals)
        counts['full'] += row.get('full') is True
        utc, source = epoch_time(clock, last_fix, leap, now)
        clocks[source] += 1
        if not clock.get('fullBiasNs'):
            label, _, relative = relative_l1(row, leap)
            if relative and not excluded(windows, label):
                counts['relative'] += 1
        if excluded(windows, utc):
            counts['omitted'] += 1
            continue
        candidates = gps_l1(row)
        counts['pairs'] += len(candidates) >= 2
        if utc is not None:
            raw_times.add(utc)
            if len(candidates) >= 2:
                pair_times.add(utc)
        if epochs is not None and candidates:
            out = dict(bootNs=now, utcMs=utc, timing=source, clock=clock, gpsL1=candidates)
            epochs.write(json.dumps(out, allow_nan=False, separators=(',', ':')) + '\n')
    if started is None:
        raise ValueError('no complete checkpoint')
    report = dict(closed=bool(counts['stop']), incomplete_tail=bool(counts['torn_tail']),
                  duration_s=round((end - started) / 1e9, 2), marks=counts['mark'],
                  gps_fix_times=len(fixes), navigation_messages=counts['nav'],
                  raw_callbacks=counts['raw'], nonempty_epochs=counts['nonempty'],
                  distinct_epochs=len(seen), repeated_clock_epochs=counts['nonempty'] - len(seen),
                  max_epoch_gap_s=round(max(max_gap, end - last_data) / 1e9, 2),
                  full_tracking_confirmed_epochs=counts['full'], clock_changes=counts['resets'],
                  signals_by_android_constellation=dict(systems), valid_adr_signals=counts['adr_valid'],
                  epoch_timing=dict(clocks), gps_l1_pair_epochs=counts['pairs'],
                  gps_l1_difference_only_epochs=counts['relative'])
    if link.windows or link.counts or link.requests_only:
        report['acquisition'] = link.summary()
        for f in fixes.values():
            if link.shared(f):
                f['shared'] = True
    trial = sensors.summary(fixes.values())
    if trial:
        report['search_sensors'] = trial
    if windows:
        report['omitted_raw_epochs'] = counts['omitted']
    return report, fixes, raw_times, pair_times


def nearest(times, t):
    i = bisect_left(times, t)
    return min(times[max(0, i-1):i+1], key=lambda v: abs(t - v), default=None)


def badge_time_ms(r):
    # Radio and picker times are truncated to seconds. Keep the receiver's
    # subsecond timestamp only for the actual fix.
    return r.utc*1000 + (r.receiver_tod_ms % 1000 if r.kind == 1 and r.receiver_tod_ms < 86400000 else 500)


def simultaneous(data, ride, fixes, windows):
    """Match raw observations on UTC, independent of the selected train or displayed position."""
    times = sorted(fixes)
    segment = 0
    last = None
    for r in slots(data):
        if not r or r.kind in (3, 5, 12, 13):
            segment += 1
            last = None
            continue
        if r.kind != 1 or r.flags & 64 or not r.utc or r.receiver_tod_ms >= 86400000:
            continue
        t = badge_time_ms(r)
        if last is not None and (not 0 < t-last <= 6500 or
                                 any(last < end and start <= t for start, end in windows)):
            segment += 1
        last = t
        if (excluded(windows, t) or min(r.x_m, r.y_m) == -(1 << 31)
                or not 1 <= r.sigma_m <= 60 or r.measured_dmps < 0):
            continue
        u = nearest(times, t)
        if u is None or abs(t-u) > 100:
            continue
        f = fixes[u]
        if not 0 <= f.get('speedMps', -1) <= 120 or not 0 <= f.get('speedSigmaMps', -1) <= 1:
            continue
        x, y = project(f['lon'], f['lat'])
        yield ((ride, segment), t, r.x_m-x, r.y_m-y, hypot(r.sigma_m, f['accuracyM']/1.5096),
               r.measured_dmps*.1, f['speedMps'])


def agreement(rows):
    """Check nominal error radii and time dependence. Both receivers contribute noise."""
    rows = tuple(rows)
    result = {}
    for name, eligible in [('all', lambda v: True), ('moving', lambda v: v > 5), ('still', lambda v: v < .5)]:
        points = {(seg, t): (x, y, uncertainty, v, phone)
                  for seg, t, x, y, uncertainty, v, phone in rows if eligible(phone)}
        if not points:
            continue
        radius = [hypot(x, y)/s for x, y, s, _, _ in points.values()]
        report = dict(n=len(points), segments=len({seg for seg, _ in points}),
                      median_distance_m=median(hypot(x, y) for x, y, *_ in points.values()),
                      within_68_pct=fmean(z <= 1.5096 for z in radius)*100,
                      within_95_pct=fmean(z <= 2.44775 for z in radius)*100,
                      median_speed_error_kmh=median(abs(v-p)*3.6 for _, _, _, v, p in points.values()),
                      badge_at_least_3_mps=sum(v >= 3 for _, _, _, v, _ in points.values()), lags={})
        for dt in (3, 6, 12, 30, 60):
            changes = []
            for (seg, t), (x, y, *_rest) in points.items():
                prev = points.get((seg, t-1000*dt))
                if prev:
                    changes.append((hypot(x-prev[0], y-prev[1]), x*prev[0]+y*prev[1] > 0))
            if changes:
                lengths, positive = zip(*changes)
                report['lags'][dt] = dict(n=len(changes), median_change_m=median(lengths),
                                          same_half_plane_pct=100*fmean(positive))
        result[name] = report
    return result


def forecast_by_age(data, fixes, windows=()):
    """Compare the recorded marker and spread with a separate receiver, once per second."""
    times = sorted(t for t, f in fixes.items() if not f.get('shared')
                   and not excluded(windows, t) and 0 < f.get('accuracyM', 0) <= 25)
    if not times:
        return {}
    def service(row):
        return row.line, row.station if row.line <= -3 else row.run, row.date

    picked = None
    samples = defaultdict(list)
    used, seen = set(), set()
    for r in slots(data):
        if r is None or r.kind in (3, 5, 12, 13) or (picked and r.boot != picked.boot):
            picked = None
        if r is None:
            continue
        if r.kind == 4:
            picked = r if r.flags & 1 and r.utc and not excluded(windows, r.utc*1000) else None
            continue
        if (r.kind not in (2, 11) or not r.utc or not (r.flags & 32) or not xy(r)
                or r.spread_m == 65535 or r.utc in seen):
            continue
        # The snapshot time is truncated to a whole second. An application
        # selection fixes identity; older records omit the exact input button.
        t = r.utc*1000 + 500
        if excluded(windows, t):
            continue
        age, source = r.age_ms, 'since_fix'
        if picked and (r.flags & 1) and service(picked) == service(r):
            dt = elapsed(picked, r)
            if abs(dt - 1000*(r.utc - picked.utc)) <= 2000:
                button = picked.measured_chain_or_unused_m
                name = 'since_pick'
                if picked.flags & 16 and 0 <= button <= 2:
                    dt += picked.age_ms
                    name = ('since_previous', 'since_here', 'since_next')[button]
                if dt <= age:
                    age, source = dt, name
        if age == U32:
            continue
        stamp = nearest(times, t)
        if stamp in used or abs(stamp - t) > 750:
            continue
        # A break splits an episode even when neither endpoint lies in it.
        if any(end > min(t-age-500, stamp) and start <= max(t, stamp) for start, end in windows):
            continue
        f = fixes[stamp]
        x, y = project(f['lon'], f['lat'])
        bucket = sum(age >= s*1000 for s in (60, 300, 600, 1200, 2400))
        state = 'platform' if r.flags & 128 else 'running'
        samples[source, state, bucket].append((hypot(r.x_m-x, r.y_m-y), r.spread_m, f['accuracyM']))
        used.add(stamp)
        seen.add(r.utc)
    result = {}
    ranges = ('<1 min', '1 to <5 min', '5 to <10 min', '10 to <20 min', '20 to <40 min', '40 min or more')
    for (source, state, k), pairs in sorted(samples.items()):
        error, width, accuracy = zip(*pairs)
        result.setdefault(source, {}).setdefault(state, {})[ranges[k]] = dict(
            separation_grid_m=stats(error), predicted_spread_m=stats(width), phone_accuracy_m=stats(accuracy))
    return result


def compare(data, fixes, raw_times, pair_times, windows=()):
    """Compare whole UTC seconds strictly inside adjacent zero-quality radio samples."""
    previous = None
    gaps, exclude = set(), set()
    if windows:
        fixes = {t: f for t, f in fixes.items() if not excluded(windows, t)}
        raw_times = {t for t in raw_times if not excluded(windows, t)}
        pair_times = {t for t in pair_times if not excluded(windows, t)}
    fix_times = sorted(fixes)
    accurate = sorted(t for t, f in fixes.items() if 0 < f.get('accuracyM', 0) <= 25)
    references = [t for t in accurate if not fixes[t].get('shared')]
    offsets = {key: [] for key in ('both_fixes', 'marker_during_badge_loss')}
    for r in slots(data):
        if r is None or r.kind in (1, 3, 5, 12, 13):
            previous = None
        if r is None or r.kind not in (1, 2):
            continue
        if not r.utc:
            previous = None
            continue
        if r.kind == 2 and r.quality == 0:
            if adjacent(previous, r, 16000):
                # time(nullptr) truncates the first sample to a whole second.
                gaps.update(range(previous.utc + 1, r.utc))
            previous = r
            key, t = 'marker_during_badge_loss', 1000 * r.utc + 500
        else:
            previous = None
            exclude.add(r.utc)
            if r.kind != 1 or r.flags & 64 or r.receiver_tod_ms >= 86400000:
                continue
            key, t = 'both_fixes', 1000 * r.utc + r.receiver_tod_ms % 1000
        if excluded(windows, t):
            continue
        stamp = nearest(references, t)
        if stamp is not None and abs(stamp - t) <= 750 and xy(r):
            f = fixes[stamp]
            x, y = project(f['lon'], f['lat'])
            offsets[key].append(hypot(x - r.x_m, y - r.y_m))
    gaps -= exclude
    if windows:
        gaps = {t for t in gaps if not excluded(windows, t * 1000)}
    dated = raw_times.union(fix_times)
    overlapping = set()
    if dated:
        lo, hi = min(dated) // 1000, max(dated) // 1000
        overlapping = {t for t in gaps if lo <= t <= hi}

    def covered(times):
        return len(gaps.intersection(t // 1000 for t in times))

    no_fix = [t for t in pair_times if not fix_times or abs(nearest(fix_times, t) - t) > 1500]
    return dict(badge_outage_s=len(gaps), within_dated_phone_span_s=len(overlapping),
                phone_fix_s=covered(fix_times), phone_fix_25m_s=covered(accurate),
                phone_raw_s=covered(raw_times), gps_l1_pair_s=covered(pair_times),
                gps_l1_pair_without_nearby_phone_fix_s=covered(no_fix),
                receiver=agreement(simultaneous(data, 0, {t: fixes[t] for t in accurate}, windows)),
                forecast_by_age=forecast_by_age(data, fixes, windows),
                separation_grid_m={k: stats(v) for k, v in offsets.items()})


def badge_sessions(paths):
    """Combine independent exports. Keep every recording boundary explicit."""
    chunks, used = [], set()
    for path in paths:
        data = collect([path])[0] if path.is_dir() else path.read_bytes()
        boots = {r.boot for r in slots(data) if r is not None}
        if not boots or boots & used:
            raise ValueError('supply each badge boot once; merge its segments with card_ride.py')
        chunks.append(data)
        used.update(boots)
    # A bad-CRC slot already splits fix, radio and selection histories.
    return bytes(ROW.size).join(chunks)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('phone', type=Path, help='one exported .jsonl.gz')
    parser.add_argument('--ride', type=Path, action='append',
                        help='private .ride or FIELDLOG folder; repeat for separate boots')
    parser.add_argument('--leap-seconds', type=int, help='GPS minus UTC if the receiver omits it')
    parser.add_argument('--epochs', type=Path, help='new private JSONL with candidate GPS L1 ranges')
    a = parse_with_windows(parser)
    if a.leap_seconds is not None and not 1 <= a.leap_seconds <= 64:
        parser.error('check GPS minus UTC in seconds')
    try:
        link = AssistLog()
        with a.phone.open('rb') as f:
            if a.epochs:
                with open(a.epochs, 'x', opener=lambda p, flags: os.open(p, flags, 0o600)) as out:
                    report, fixes, times, pairs = read_session(f, a.leap_seconds, out, a.exclude_utc, link)
            else:
                report, fixes, times, pairs = read_session(f, a.leap_seconds, windows=a.exclude_utc, link=link)
        if a.ride:
            data = badge_sessions(a.ride)
            if link.replies or link.early:
                report['badge_link'] = link.deliveries(slots(data))
            report['comparison'] = compare(data, fixes, times, pairs, a.exclude_utc)
        print(json.dumps(report, allow_nan=False, indent=2))
    except (OSError, ValueError, KeyError, TypeError, zlib.error) as error:
        parser.exit(1, f'{error}\n')


if __name__ == '__main__':
    main()
