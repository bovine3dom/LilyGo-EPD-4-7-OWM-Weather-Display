#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Trace GNSS acquisition in a private .ride or FIELDLOG session, even before the first fix."""
import argparse
from bisect import bisect_right
from collections import Counter, defaultdict
from dataclasses import dataclass
import json
from math import cos, fsum, hypot, radians, sin, sqrt
from pathlib import Path
from statistics import median

from card_ride import collect
from decode_flight import ROW, slots
from nav_health import Window
from rail_shadows import Detector, report as level
from raw_gnss import GPS_EPOCH, WEEK, parse, tick_delta, time_tag, unique


STATES = ('invalid', 'input', 'coarse', 'held', 'projected', 'quick', '2D', '3D', 'combined')
SYSTEMS = ('gps', 'glo')
CLOCK_SPREAD_S = 3
# The badge RTC can drift in light sleep. A minute can change the scheduled departure.
BADGE_GAP_S = 60


def load(path):
    return collect([path])[0] if path.is_dir() else path.read_bytes()


@dataclass
class Segment:
    start: int  # slot index in the original file
    rows: list
    data: bytes

    def elapsed(self, ms):
        return tick_delta(ms, self.rows[0].ms) / 1000


def segments(blob, first=0):
    if len(blob) % ROW.size or not 0 <= first <= len(blob) // ROW.size:
        raise ValueError('check the 80-byte slot boundary')
    rows = []
    for i, r in enumerate(slots(blob[first * ROW.size:]), first):
        # A buffered fix can follow a newer RF sample. Use the signed delta for millis() wrap.
        if rows and (r is None or r.boot != rows[-1].boot or r.kind in (3, 13)
                     or tick_delta(r.ms, rows[-1].ms) < -5000):
            yield Segment(start, rows, blob[start * ROW.size:i * ROW.size])
            rows = []
        if r is not None:
            if not rows:
                start = i
            rows.append(r)
    if rows:
        yield Segment(start, rows, blob[start * ROW.size:(start + len(rows)) * ROW.size])


def rf_level(r):
    if r.listed == 255:
        return 'unknown'
    return level(dict(groups=hex(r.systems), listed=r.listed, cn=r.signals, ge25=r.good_signals, q=r.quality))


def radio(segment):
    window, detector, fades = Window(), Detector(max_step_ms=16000), []
    # At the slower recorder cadence a brief glimpse of open sky can occupy only one sample.
    # Keep these weaker hypotheses separate from the detector that supplies route fits.
    glimpses, possible = Detector(max_step_ms=16000, strong_ms=0), []
    counts = Counter()
    best = None
    for r in segment.rows:
        if r.kind == 12:  # Every endurance window has its own acquisition and power policy.
            detector.reset()
            glimpses.reset()
            window.boundary()
        if r.kind != 2:
            continue
        window.radio(r.ms, r.quality, r.listed, r.signals, r.good_signals, r.systems)
        if window.strong and (best is None or window.longest > best[0]):
            best = window.longest, segment.elapsed(window.start), segment.elapsed(r.ms)
        state = rf_level(r)
        counts[state] += 1
        event = detector.feed(segment.elapsed(r.ms), r.ms, state)
        if event:
            fades.append(event)
        weak = glimpses.feed(segment.elapsed(r.ms), r.ms, state)
        if weak and weak.exit[0] - weak.entry[1] >= 45:
            possible.append(weak)
    out = window.output()
    summary = {k: out[k] for k in ('radio', 'max_signals', 'max_at_least_25',
               'longest_observed_four_at_25_without_fix_s', 'radio_gaps_over_16s')}
    if best:
        summary['strong_no_fix_window_s'] = best[1:]
    summary.update(reception=counts, fades=[dict(entry_s=e.entry, exit_s=e.exit) for e in fades])
    summary['brief_flank_only'] = [dict(entry_s=e.entry, exit_s=e.exit) for e in possible
                                   if all(e.exit[1] < f.entry[0] or f.exit[1] < e.entry[0] for f in fades)]
    return summary, fades


@dataclass
class Epoch:
    t: float
    tick: int
    parts: dict
    nearby: object = None
    window: int = 0

    def gps_time(self):
        """Tentative UTC seconds. NAV-CLOCK uses ms; NAV-SOL uses s. Keep flag 7 as an empirical filter."""
        if 'clock' not in self.parts:
            return None
        c = self.parts['clock']['clocks'][0]
        if (c['valid'] != 7 or not 1 <= c['leap_s'] <= 30 or not 2000 <= c['week'] < 5000
                or not 0 <= c['tow_raw'] < 1000 * WEEK or not abs(c['dt_utc_s']) < 1):
            return None
        return GPS_EPOCH + c['week'] * WEEK + c['tow_raw'] / 1000 - c['leap_s'] - c['dt_utc_s']


def packets(segment):
    rounds, _, counts = parse(segment.data)
    epochs = []
    # The field build polls three packets together. The older survey can span multiple epochs.
    # Type 10's utc field is the request ID. Group by request AND receiver uptime.
    for group in rounds.values():
        pending = defaultdict(dict)
        for part, items in group.packets.items():
            if part in ('ranges', 'sv-before', 'sv-after'):
                counts[part + '_frames'] += sum(p['data'] is not None for p in items)
            if part == 'ranges':
                # Count numeric fields, including unsolicited measurement frames.
                # Time, geometry and clock checks belong to the separate range solver.
                for packet in items:
                    if packet['data'] is not None:
                        numeric = sum(1 for (system, sv), sat in unique(packet['data']['satellites']).items()
                                      if sat and system == 0 and 1 <= sv <= 32 and sat['tracking'] & 1
                                      and 1e6 < sat['pseudorange_m'] < 1e8)
                        counts['numeric_gps_ranges'] += numeric
                        counts['two_numeric_gps_frames'] += numeric >= 2
            if part not in ('sol', 'clock', *SYSTEMS):
                continue
            for packet in items:
                d = packet['data']
                if d is None:
                    continue
                if part == 'sol' and max(d['position_state'], d['velocity_state']) >= len(STATES):
                    counts['bad_states'] += 1
                    continue
                group_at_tick = pending[d['rx_ms']]
                if part in group_at_tick:
                    counts['duplicate_parts'] += 1
                    group_at_tick[part] = None
                else:
                    group_at_tick[part] = (segment.elapsed(packet['ms']), d)
        for tick, items in pending.items():
            keep = {key: pair for key, pair in items.items() if pair is not None}
            if keep:
                epochs.append(Epoch(min(t for t, _ in keep.values()), tick, {k: v for k, (_, v) in keep.items()}))
    # GGA comes from the preceding RF/context sample. It has a different clock from NAV.
    samples = sorted((r for r in segment.rows if r.kind in (2, 11, 12)), key=lambda r: segment.elapsed(r.ms))
    times = [segment.elapsed(r.ms) for r in samples]
    boundaries = [segment.elapsed(r.ms) for r in samples if r.kind == 12]
    for e in epochs:
        e.window = bisect_right(boundaries, e.t)
        i = bisect_right(times, e.t) - 1
        if i >= 0 and samples[i].kind != 12 and e.t - times[i] <= 5.5:
            e.nearby = samples[i]
    return sorted(epochs, key=lambda e: e.t), counts


def clock_check(segment, epochs):
    """Compare time progression against the badge tick, separate from the position state."""
    flags, checks = Counter(), Counter()
    times = []
    for a, b in zip(epochs, epochs[1:]):
        dt = b.t - a.t
        if a.window != b.window:
            checks['endurance_boundaries'] += 1
        elif 5 <= dt <= 300:
            rx = tick_delta(b.tick, a.tick) / 1000
            checks['uptime_pairs'] += 1
            checks['uptime_discontinuities'] += abs(rx - dt) > 5
    for e in epochs:
        if 'clock' in e.parts:
            flags[e.parts['clock']['clocks'][0]['valid']] += 1
        utc = e.gps_time()
        if utc is None:
            continue
        times.append((e.t, utc - e.t))
        s = e.parts.get('sol')
        if s and s['time_source'] == 0 and time_tag(s) is not None:
            c = e.parts['clock']['clocks'][0]
            checks['sol_time_pairs'] += 1
            checks['sol_time_disagreements'] += abs(time_tag(s) - c['week'] * WEEK - c['tow_raw'] / 1000) > 1
    offsets = [offset for t, offset in times]
    spread = max(offsets) - min(offsets) if times else None
    summary = dict(gps_flag_bytes=flags, plausible=len(times), comparisons=checks,
                   offset_spread_s=round(spread, 3) if times else None)
    stable = (len(times) >= 3 and times[-1][0] - times[0][0] >= 60 and spread <= CLOCK_SPREAD_S
              and not checks['sol_time_disagreements'] and not checks['uptime_discontinuities'])
    origin = median(offsets) if times else None
    if spread is not None and spread > CLOCK_SPREAD_S:
        a, b = max(zip(times, times[1:]), key=lambda pair: abs(pair[1][1] - pair[0][1]))
        if abs(b[1] - a[1]) > CLOCK_SPREAD_S:
            summary['largest_step'] = dict(from_s=a[0], to_s=b[0], change_s=round(b[1] - a[1], 3))
    if times:
        fixes = [abs(r.utc - segment.elapsed(r.ms) - origin) for r in segment.rows if r.kind == 1 and r.utc]
        if fixes:
            summary['accepted_fix'] = dict(rows=len(fixes), max_difference_s=round(max(fixes), 2))
            stable &= max(fixes) <= 5
        # Both CASIC replies can agree on the same stale time after wake. RF and poll
        # context rows carry the badge clock, which keeps running with the receiver off.
        badge = [r.utc - segment.elapsed(r.ms) for r in segment.rows if r.kind in (2, 11) and r.utc]
        if badge:
            reference = median(badge)
            gap = max(abs(t - reference) for t in offsets)
            conflict = gap > BADGE_GAP_S
            summary['badge_clock'] = dict(rows=len(badge), conflict=conflict,
                                          max_difference_s=round(gap, 2),
                                          first_nav_delta_s=round(offsets[0] - reference, 2),
                                          last_nav_delta_s=round(offsets[-1] - reference, 2))
            if conflict and not fixes:
                stable = False
    summary['consistent_candidate'] = stable
    return summary, origin if stable else None


def channels(packet):
    # Count distinct SVs. Two channels assigned to one SV give one line of sight.
    counts = Counter(s['sv'] for s in packet['satellites'])
    return {s['sv']: s for s in packet['satellites'] if s['sv'] and counts[s['sv']] == 1}


def pdop(sats):
    """Unweighted 3D geometry for one constellation, conditional on the reported sky directions."""
    sight = []
    for s in sats:
        a, e = s['azimuth_deg'], s['elevation_deg']
        if 0 <= a <= 360 and 0 < e <= 90:
            az, el = radians(a), radians(e)
            sight.append((cos(el) * sin(az), cos(el) * cos(az), sin(el)))
    if len(sight) < 4:
        return None
    # Eliminate a common clock by centring the directions. PDOP² = trace(inv(H' H)).
    def centre(values):
        mean = fsum(values) / len(values)
        return [v - mean for v in values]
    def dot(u, v):
        return fsum(x * y for x, y in zip(u, v))
    x, y, z = map(centre, zip(*sight))
    a, b, c = dot(x, x), dot(x, y), dot(x, z)
    d, e, f = dot(y, y), dot(y, z), dot(z, z)
    det = a * (d*f - e*e) - b * (b*f - c*e) + c * (b*e - c*d)
    if det <= 1e-10:
        return None
    return round(sqrt((d*f - e*e + a*f - c*c + a*d - b*b) / det), 2)


def nav(epochs, timeline):
    position, velocity, evidence = Counter(), Counter(), Counter()
    systems = defaultdict(Counter)
    previous, detail = {}, []
    for e in epochs:
        item = dict(at_s=round(e.t, 3))
        if 'clock' in e.parts:
            item['gps_clock_flags'] = e.parts['clock']['clocks'][0]['valid']
        if e.nearby is not None:
            item.update(nearby_q=e.nearby.quality, reception=rf_level(e.nearby))
        sol = e.parts.get('sol')
        if sol:
            p, v = sol['position_state'], sol['velocity_state']
            position[STATES[p]] += 1
            velocity[STATES[v]] += 1
            item.update(position=STATES[p], velocity=STATES[v], used=sol['used'])
            if p in (6, 7):
                evidence['measured_sol'] += 1
                evidence['measured_sol_near_q0'] += item.get('nearby_q') == 0
            if v in (6, 7) and p not in (6, 7) and hypot(*sol['velocity_ecef_mps']) < 150 and 0 <= sol['speed_variance'] < 10000:
                evidence['velocity_only_candidates'] += 1
        for system in SYSTEMS:
            if system not in e.parts:
                continue
            stats = systems[system]
            svs = channels(e.parts[system])
            strong = {k for k, s in svs.items() if 25 <= s['cn_dbhz'] <= 99}
            pr = {k for k, s in svs.items() if s['tracking'] & 1}
            orbit = {k for k, s in svs.items() if s['prediction_flags'] & 0xd0 == 0xc0}
            both = orbit & pr
            stats['reports'] += 1
            stats['with_sol_and_clock'] += bool(sol and 'clock' in e.parts)
            item[system] = dict(at25=len(strong), range_flags=len(pr), ephemeris=len(orbit), both=len(both))
            for k, n in item[system].items():
                stats['max_' + k] = max(stats['max_' + k], n)
            if len(both) >= 4:
                dilution = pdop(svs[k] for k in both)
                item[system]['possible_pdop'] = dilution
                if dilution is not None:
                    stats['geometry_samples'] += 1
                    if sol and sol['position_state'] not in (6, 7):
                        key = 'best_possible_pdop_without_2d_3d'
                        stats[key] = min(dilution, stats.get(key, dilution))
            stats['strong_sv_samples'] += len(strong)
            stats['strong_without_range_flag'] += len(strong - pr)
            stats['strong_range_without_ephemeris'] += len((strong & pr) - orbit)
            stats['strong_with_both'] += len(strong & both)
            if sol and sol['position_state'] not in (6, 7):
                stats['two_both_without_2d_3d'] += len(both) >= 2
                stats['four_both_without_2d_3d'] += len(both) >= 4
            if system in previous:
                old, hi, eph = previous[system]
                delta = e.t - old.t
                if e.window == old.window and 10 <= delta <= 190 and abs(tick_delta(e.tick, old.tick) / 1000 - delta) <= 5:
                    same = hi & strong
                    stats['repeat_strong_sv'] += len(same)
                    stats['gained_ephemeris'] += len((same - eph) & orbit)
                    stats['lost_ephemeris'] += len((same & eph) - orbit)
            previous[system] = e, strong, orbit
        if timeline:
            detail.append(item)
    out = dict(position=position, velocity=velocity, evidence=evidence, channels=systems)
    if timeline:
        out['epochs'] = detail
    return out


def report(blob, first=0, timeline=False):
    rows = []
    for s in segments(blob, first):
        epochs, counts = packets(s)
        clocks, _ = clock_check(s, epochs)
        rf, _ = radio(s)
        kinds = Counter(r.kind for r in s.rows)
        rows.append(dict(start_slot=s.start, span_s=s.elapsed(s.rows[-1].ms), accepted_fixes=kinds[1],
                         endurance_events=kinds[12], resets_of_trip=kinds[5], **rf, packets=counts,
                         clock=clocks, nav=nav(epochs, timeline)))
    return dict(damaged_slots=sum(r is None for r in slots(blob[first * ROW.size:])), segments=rows)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('capture', type=Path)
    p.add_argument('--from-slot', type=int, default=0)
    p.add_argument('--timeline', action='store_true', help='include per-epoch counts and relative times')
    args = p.parse_args()
    try:
        print(json.dumps(report(load(args.capture), args.from_slot, args.timeline), indent=2, allow_nan=False))
    except (OSError, ValueError) as error:
        p.error(str(error))


if __name__ == '__main__':
    main()
