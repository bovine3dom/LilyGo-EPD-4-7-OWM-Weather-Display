#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Estimate opportunities for short phone GNSS requests in paired ride logs.

The original phone ran continuously. Mask its callbacks to compare schedules;
measure real receiver start times and power separately on a phone.
"""
import argparse
from bisect import bisect_left, bisect_right
from dataclasses import dataclass
import json
from pathlib import Path
from statistics import median
import zlib

from decode_flight import slots
from flight_report import adjacent, stats
from phone_gnss import badge_sessions, checkpoints
from phone_lnav import Broadcasts, code_epoch, observations_at, pair_check, reference, stationary_error
from utc_windows import instant


@dataclass(frozen=True)
class Request:
    at: int  # UTC ms, from a badge observation
    since: int  # start of the current badge outage
    end: int


def plan(data, start, end, *, spacing_s=600, duration_s=15, sky=None):
    """Use only the badge history up to each request. Preserve the budget across reboots."""
    previous = first = None
    gaps, measured, candidates = set(), set(), []
    for r in slots(data):
        if r is None or r.kind in (1, 3, 5, 12, 13):
            previous = None
        if r is None or r.kind not in (1, 2):
            continue
        t = r.utc * 1000 + 500  # radio snapshots have whole-second resolution
        if not r.utc or not start <= t < end:
            previous = None
            continue
        if r.kind == 1 or r.quality != 0:
            if sky is not None and r.kind == 1 and r.quality:
                sky.append((t, r.good_signals))
            measured.add(r.utc)
            previous = None
            continue
        if adjacent(previous, r, 16000) and previous.utc <= r.utc:
            gaps.update(range(previous.utc + 1, r.utc))
        else:
            first = t
        previous = r
        # Ask early when the train has a broad distribution or no visible marker.
        if t-first >= 60000 and (not (r.flags & 32) or r.spread_m >= 300 or t-first >= 600000):
            candidates.append((t, first))
    requests = []
    for t, first in sorted(candidates):
        if requests and t-requests[-1].at < spacing_s*1000:
            continue
        if t + duration_s*1000 <= end:
            requests.append(Request(t, first, t + duration_s*1000))
    return gaps - measured, requests


def has_pair(signals, week, nav):
    count = 0
    for m in signals:  # gps_l1 has already deduplicated the satellites
        if any(e.valid(week, m['txNs']/1e9) for e in nav.orbits.get(m['sv'], ())):
            count += 1
            if count == 2:
                return True
    return False


def compare_refresh(events, requests, fixes, start, end, sky=()):
    """Mask a continuous phone recording. Hold the original request and fix deadlines fixed."""
    minute = 60000
    base = [(r.at, r.end) for r in requests]
    # Each tuple is (delivery ms, nav message, request, GPS week, raw signals).
    # All raw epochs already passed the measurement AND arrival window tests.
    fixed = {limit: {r for r in requests
                     if any(h <= limit and r.at <= t < r.end and a < r.end for t, a, h in fixes)}
             for limit in (25, 100)}

    def reception(row):
        # Subframes 4 and 5 show that the phone can decode a broadcast, too.
        # Only the LNAV decoder can decide whether to accept orbit data.
        return row['status'] in (1, 2) and 1 <= row['sv'] <= 32 and 1 <= row['subId'] <= 5

    def evaluate(extra):
        windows = []
        for lo, hi in sorted(base + extra):
            if windows and windows[-1][1] >= lo:
                windows[-1] = windows[-1][0], max(windows[-1][1], hi)
            else:
                windows.append((lo, hi))
        starts = [lo for lo, hi in windows]
        bank, pairs = Broadcasts(), set()
        for arrival, row, r, week, signals in events:
            if row:
                i = bisect_right(starts, arrival)-1
                if i >= 0 and starts[i]+6000 <= arrival < windows[i][1]:
                    bank.receive(row)
            elif r not in pairs and has_pair(signals, week, bank):
                pairs.add(r)
        return dict(extra_sessions=len(extra), active_s=sum(hi-lo for lo, hi in windows)/1000,
                    distinct_orbits=len(bank.orbits), pair_windows=len(pairs),
                    pairs_without_25m_fix=len(pairs-fixed[25]), pairs_without_100m_fix=len(pairs-fixed[100]))

    # Compare one-minute starts across the day. The first 15 s of navigation
    # reception is observable on a probe. Use a fresh decoder for each block.
    blocks = [Broadcasts() for _ in range((end-start)//minute)]
    early = [set() for _ in blocks]
    for arrival, row, _, _, _ in events:
        if not row:
            continue
        i, age = divmod(int(arrival-start), minute)
        if not 0 <= i < len(blocks) or age < 6000:
            continue
        blocks[i].receive(row)
        if age < 15000 and reception(row):
            early[i].add(row['sv'])
    def outcome(banks):
        return dict(minutes=len(banks), empty=sum(not b.orbits for b in banks),
                    two_or_more=sum(len(b.orbits) >= 2 for b in banks),
                    four_or_more=sum(len(b.orbits) >= 4 for b in banks))

    def extend():
        # Only extend a request that has already received usable subframes
        # from two satellites. Decide at its original deadline.
        potential = [set() for _ in requests]
        times = [r.at for r in requests]
        for arrival, row, _, _, _ in events:
            if row:
                i = bisect_right(times, arrival)-1
                if i >= 0 and times[i]+6000 <= arrival < requests[i].end and reception(row):
                    potential[i].add(row['sv'])
        extra = []
        for i, r in enumerate(requests):
            if len(potential[i]) >= 2 and r.at+minute <= end and (not extra or r.at-extra[-1][0] >= 120*minute):
                extra.append((r.at, r.at+minute))
        return extra

    # Take an independent orbit window when the badge has good reception.
    # Measure sensitivity to discovery latency and GPS broadcast phase.
    def sunlight(seconds, required, probe):
        windows = []
        available = start
        for t, good in sorted(sky):
            if t < available or good < required:
                continue
            at = t + seconds*1000
            if at + minute > end:
                break
            early = {row['sv'] for arrival, row, _, _, _ in events
                     if row and at+6000 <= arrival < at+15000 and reception(row)}
            full = not probe or len(early) >= 2
            duration = minute if full else 15000
            windows.append((at, at+duration))
            available = at+minute*61
        return evaluate(windows)

    def opportunity(required, probe):
        if not sky:
            return {}
        trials = [sunlight(seconds, required, probe) for seconds in range(30)]
        return {key: stats([trial[key] for trial in trials]) for key in trials[0]}

    # Stagger the second as well as the minute to sample all 30 phases
    # of the GPS frame. Give each offset its own empty cache.
    def periodic(offset, period):
        first = start+offset*minute+(offset%30)*1000
        return [(t, t+minute) for t in range(first, end-minute+1, period*minute)]
    schedules = [evaluate(periodic(offset, 120)) for offset in range(120)]
    hourly = [evaluate(periodic(offset, 60)) for offset in range(60)]
    return dict(minutes_by_early_nav={
                    label: outcome([b for b, sv in zip(blocks, early) if min(len(sv), 2) == i])
                    for i, label in enumerate(('none', 'one', 'two_or_more'))},
                short_only=evaluate([]), first_minute=evaluate([(start, start+minute)] if end-start >= minute else []),
                hourly=hourly[0], hourly_by_phase={k: stats([s[k] for s in hourly]) for k in hourly[0]},
                every_two_hours=schedules[0],
                every_two_hours_by_phase={k: stats([s[k] for s in schedules]) for k in schedules[0]},
                local_fix={n: opportunity(n, False) for n in (2, 4, 6)},
                local_probe=opportunity(4, True), extend_on_nav=evaluate(extend()))


RADII = (25, 60, 100, 1000)


@dataclass
class PhoneSky:
    """One opportunity per search, even if a signal has several frequencies."""
    reports: int = 0
    signals: int = 0
    directions: int = 0
    extra_system: bool = False

    def add(self, row):
        visible, bearings = set(), set()
        for sv in row['satellites']:
            key = sv.get('system', 0), sv.get('sv', 0)
            if min(key) <= 0 or not 0 < sv.get('cn0', 0) <= 99:
                continue
            visible.add(key)
            if 0 < sv.get('elDeg', 0) < 90 and 0 <= sv.get('azDeg', -1) <= 360:
                bearings.add(key)
                # The paired ride recorder stores GPS and GLONASS. The phone
                # also supplies directions for BeiDou and Galileo (GnssStatus).
                self.extra_system |= key[0] in (5, 6)
        self.reports += 1
        self.signals = max(self.signals, len(visible))
        self.directions = max(self.directions, len(bearings))


def missed_sky(skies):
    return dict(misses=len(skies),
                no_status=sum(not sky.reports for sky in skies),
                status_without_signal=sum(bool(sky.reports) and not sky.signals for sky in skies),
                with_signal=sum(bool(sky.signals) for sky in skies),
                with_direction=sum(bool(sky.directions) for sky in skies),
                with_two_directions=sum(sky.directions >= 2 for sky in skies),
                with_beidou_or_galileo=sum(sky.extra_system for sky in skies))


def opportunities(fixes, skies, pairs, start):
    """Count overlapping options after a fresh 60 m miss. The cache is an upper bound."""
    stamps = [t for t, _, _ in fixes]
    previous = start
    missed, older, coarse = [], [], []
    cached = current = 0
    for req in skies:
        a = bisect_left(stamps, max(previous, req.since, req.at-600000))
        b = bisect_left(stamps, req.at)
        c = bisect_left(stamps, req.end)
        previous = req.end
        # Use the newest eligible previous position even when an older one
        # has a smaller radius. This approximates a single provider cache.
        last = next(((req.at-t, h) for t, arrival, h in reversed(fixes[a:b]) if arrival <= req.at), None)
        best = min((h for t, arrival, h in fixes[b:c] if arrival < req.end and 0 <= arrival-t <= 5000),
                   default=None)
        if best is not None and best <= 60:
            current += 1
            continue
        missed.append(req)
        if last and last[1] <= 60:
            if last[0] <= 5000:
                cached += 1
            else:
                older.append(last[0]/1000)
        if best is not None:
            coarse.append(best)

    return dict(fresh=current, cache_5s=cached, cache_older_s=stats(older),
                coarse_radius_m=stats(coarse), sky=missed_sky([skies[r] for r in missed]),
                gps_pair=sum('timing' in pairs[r] for r in missed),
                pair_with_burst_orbits=sum('burst_orbits' in pairs[r] for r in missed),
                pair_with_continuous_orbits=sum('continuous_orbits' in pairs[r] for r in missed))


def replay(rows, gaps, requests, start, end, *, refresh=False, sky=()):
    """Use receipt order for orbit availability and the observation epoch for positions."""
    always, sparse = Broadcasts(), Broadcasts()
    events = []
    fixes, candidates, geometry, seen = [], set(), set(), set()
    extra, with_orbits = set(), set()
    anchor = None
    pairs = {r: set() for r in requests}
    skies = {r: PhoneSky() for r in requests}
    times = [r.at for r in requests]
    last = -1
    clock_errors = 0
    for row in rows:
        if not row or row['type'] not in ('nav', 'raw', 'sky', 'fix'):
            continue
        # A wall clock several seconds ahead used to discard timely GPS fixes.
        # Timestamp delivery with the elapsed clock and the latest GPS epoch.
        now = row['wallMs']
        if row['type'] == 'fix':
            if row['mock'] or not 0 < row.get('accuracyM', 0) <= 1000:
                continue
            t = row['utcMs']
            delay = (row['bootNs']-row['elapsedNs'])/1e6
            if delay < 0 or abs(now-t-delay) > 5000:
                clock_errors += 1
                continue
            if not start <= t < end:
                continue
            anchor = t, row['elapsedNs']
        if anchor:
            arrival = anchor[0] + (row['bootNs']-anchor[1])/1e6
            if abs(arrival-now) <= 5000:
                now = arrival
            else:
                anchor = None
        if not start <= now < end:
            continue
        if row['bootNs'] < last:
            raise ValueError('supply one time-ordered phone recording')
        last = row['bootNs']
        i = bisect_right(times, now)-1
        req = requests[i] if i >= 0 and now < requests[i].end else None
        if row['type'] == 'sky':
            if req:
                skies[req].add(row)
            continue
        if row['type'] == 'nav':
            if row['messageType'] == 0x101:
                always.receive(row)
                if refresh:
                    events.append((now, row, None, None, None))
                # A GPS L1 subframe lasts six seconds. Exclude a partial first one.
                if req and now >= req.at+6000:
                    sparse.receive(row)
            continue
        if row['type'] == 'fix':
            fixes.append((row['utcMs'], now, row['accuracyM']))
            continue
        clock = row['clock']
        key = clock['discontinuities'], clock['timeNs']
        if key in seen or not row['signals']:
            continue
        seen.add(key)
        t, week, signals = code_epoch(row)
        if t is None or not start <= t < end or abs(now-t) > 5000 or len(signals) < 2:
            continue
        candidates.add(t)
        live = has_pair(signals, week, always)
        if 'relative_m' in signals[0]:
            extra.add(t)
            if live:
                with_orbits.add(t)
        if live:
            geometry.add(t)
        if req and req.at <= t < req.end:
            if refresh:
                events.append((now, None, req, week, signals))
            pairs[req].add('timing')
            if live:
                pairs[req].add('continuous_orbits')
            if has_pair(signals, week, sparse):
                pairs[req].add('burst_orbits')

    fixes.sort()
    result = dict(badge_outage_s=len(gaps), l1_pair_s=covered(gaps, candidates),
                  pair_with_prior_orbits_s=covered(gaps, geometry),
                  difference_only_s=covered(gaps, extra),
                  difference_only_with_prior_orbits_s=covered(gaps, with_orbits),
                  rejected_clock_fixes=clock_errors, requests=len(requests),
                  assist_60m=opportunities(fixes, skies, pairs, start),
                  maximum_active_s=sum(r.end-r.at for r in requests)//1000,
                  by_accuracy_m={limit: evaluate(gaps, pairs, geometry, start,
                                                [(t, a) for t, a, h in fixes if h <= limit])
                                 for limit in RADII})
    if refresh:
        result['orbit_refresh'] = compare_refresh(events, requests, fixes, start, end, sky)
    return result


def covered(gaps, values):
    return len(gaps.intersection(t//1000 for t in values))


def evaluate(gaps, pairs, geometry, start, fix):
    epochs = [t for t, _ in fix]

    def stale(t):
        j = bisect_right(epochs, t)
        return t-start >= 30000 and (j == 0 or t-epochs[j-1] >= 30000)

    # An upper bound for a cache populated by another app. Require a *new*
    # observation since both the start of this outage and the previous request.
    cache_age = []
    hits = {0: 0, 5: 0, 10: 0}
    fallback = dict(timing=0, continuous_orbits=0, burst_orbits=0)
    previous = start
    for req, available in pairs.items():
        a = bisect_left(epochs, max(req.since, previous, req.at-600000))
        b = bisect_left(epochs, req.at)
        cached = [t for t, arrival in fix[a:b] if arrival <= req.at]
        if cached:
            cache_age.append((req.at-max(cached))/1000)
        previous = req.end
        c = bisect_left(epochs, req.end)
        fresh = [t for t, arrival in fix[b:c] if arrival < req.end]
        for delay in hits:
            hits[delay] += any(t >= req.at+1000*delay for t in fresh)
        if not fresh:
            for k in available:
                fallback[k] += 1
    return dict(fix_s=covered(gaps, epochs),
                pair_after_30s_without_fix_s=covered(gaps, (t for t in geometry if stale(t))),
                continuous_cache_age_s=stats(cache_age), fresh_windows_by_startup_s=hits,
                pair_windows_without_fix=fallback)


def seed_orbits(nav, seed, header):
    """Use only previously recorded navigation messages from this phone boot."""
    it = iter(seed)
    first = next(it, None)
    if not first or first['type'] != 'start' or first.get('model') != header.get('model'):
        raise ValueError('supply an earlier recording from the same phone')
    last = first
    completed = []
    for row in it:
        if not row or row['type'] == 'start' or last['type'] == 'stop' or row['bootNs'] < last['bootNs']:
            raise ValueError('supply one complete seed recording')
        if row['type'] == 'nav':
            n = len(nav.orbits)
            nav.receive(row)
            if len(nav.orbits) > n:
                completed.append(round((row['bootNs']-first['bootNs'])/1e9, 3))
        last = row
    gap = (header['bootNs'] - last['bootNs'])/1e6
    if (last['type'] != 'stop' or not 0 <= gap < 4*3600000
            or abs(header['wallMs']-last['wallMs']-gap) > 5000):
        raise ValueError('use a completed seed from the same boot before this test')
    return completed


def trial(rows, seed=None, *, stationary=False, nearby=None):
    """Measure actual request windows on the phone's elapsed clock, including sleep."""
    it = iter(rows)
    header = next(it, None)
    if not header or header.get('type') != 'start' or not header.get('windowMs'):
        raise ValueError('supply a short GPS test recording')
    nav = Broadcasts()
    completed = seed_orbits(nav, seed, header) if seed is not None else []
    checks, nearby_checks = [], []
    width = header['windowMs'] * 10**6
    current = cached = None
    samples, seen, wall_skew = [], set(), []
    closed = False
    for row in it:
        if not row:
            continue
        kind = row['type']
        if closed or kind == 'start':
            raise ValueError('supply one recording')
        if kind == 'stop':
            closed = True
        elif kind == 'lastKnown':
            cached = row
        elif kind == 'windowStart':
            t = row['requestNs']
            if current or (samples and t <= samples[-1]['end']):
                raise ValueError('overlapping GPS samples')
            current = dict(start=t, charge=row.get('chargeUah'), charging=row['charging'],
                           interactive=row['interactive'], first={}, cache=None, signal=None,
                           empty=0, pairs=0, differences=0, matched=0, early=[], reference=None,
                           sky=PhoneSky(), fresh=False)
            # Omit the previous probe's own fix. Only age and accuracy are needed.
            if cached and not cached['mock'] and 0 < cached.get('accuracyM', 0) <= 100:
                age = t - cached['elapsedNs']
                if 0 <= age <= 600 * 10**9 and (not samples or cached['elapsedNs'] > samples[-1]['end']):
                    current['cache'] = age / 1e9
            cached = None
        elif current and kind == 'nav':
            if 0 <= row['bootNs']-current['start'] < width:
                nav.receive(row)
        elif current and kind in ('raw', 'sky'):
            age = row['bootNs']-current['start']
            if not 0 <= age < width:
                continue
            if kind == 'sky':
                current['sky'].add(row)
            if row.get('signals') or row.get('satellites'):
                if current['signal'] is None:
                    current['signal'] = age/1e9
            elif kind == 'raw' and age < 5*10**9:
                current['empty'] += 1
            if not row.get('signals'):
                continue
            clock = row['clock']
            if 'elapsedNs' in clock and not current['start'] <= clock['elapsedNs'] <= row['bootNs']:
                continue
            key = clock['discontinuities'], clock['timeNs']
            if key in seen:
                continue
            seen.add(key)
            _, week, signals = code_epoch(row)
            if len(signals) >= 2:
                current['pairs'] += 1
                current['differences'] += 'relative_m' in signals[0]
                # Match in receipt order. Freeze the geometry here, before
                # later navigation messages or Android fixes can arrive.
                obs = observations_at(signals, week, nav.orbits)
                if len(obs) >= 2:
                    current['matched'] += 1
                    if 100 not in current['first']:
                        current['early'].append((age/1e9, obs))
        elif current and kind == 'fix' and not row['mock']:
            # Charge for callback latency, including time queued on the phone.
            t = current['start']
            if t <= row['elapsedNs'] <= row['bootNs'] < t + width:
                wall_skew.append(row['wallMs']-row['utcMs']-(row['bootNs']-row['elapsedNs'])/1e6)
                if (stationary and current['reference'] is None and 0 < row.get('accuracyM', 0) <= 25
                        and 'ellipsoidM' in row):
                    current['reference'] = row
                if 0 < row.get('accuracyM', 0) <= 60 and row['bootNs']-row['elapsedNs'] <= 5*10**9:
                    current['fresh'] = True
                for limit in RADII:
                    if 0 < row.get('accuracyM', 0) <= limit:
                        current['first'].setdefault(limit, (row['bootNs']-t)/1e9)
        elif kind == 'windowEnd':
            if not current or row['bootNs'] < current['start']:
                raise ValueError('unpaired GPS sample')
            current['end'] = row['bootNs']
            current['charging'] |= row['charging']
            early = current.pop('early')
            reference = current.pop('reference')
            for age, obs in early:
                label = dict(window=len(samples)+1, received_s=round(age, 3), satellites=len(obs))
                if reference is not None:
                    checks.append(dict(label, **stationary_error(obs, reference)))
                if nearby is not None:
                    nearby_checks.append(dict(label, **pair_check(obs, nearby)))
            current['early_count'] = len(early)
            current['first_pair'] = early[0][0] if early else None
            samples.append(current)
            current = None
    intervals = [(b['start']-a['start'])/1e9 for a, b in zip(samples, samples[1:])]
    result = dict(closed=closed, complete=len(samples), partial=current is not None,
                  starts_screen_off=sum(not r['interactive'] for r in samples),
                  spacing_s=stats(intervals),
                  window_s=stats([(r['end']-r['start'])/1e9 for r in samples]),
                  cache_100m_age_s=stats([r['cache'] for r in samples if r['cache'] is not None]),
                  first_delivery_s_by_accuracy_m={
                      n: stats([r['first'][n] for r in samples if n in r['first']])
                      for n in RADII},
                  sky_without_60m_fix=missed_sky([r['sky'] for r in samples if not r['fresh']]))
    result.update(wall_minus_gps_ms=stats(wall_skew),
                  first_signal_s=stats([r['signal'] for r in samples if r['signal'] is not None]),
                  seeded_satellites=len(completed), seed_completion_s=completed,
                  matched_epochs_before_100m_fix=sum(r['early_count'] for r in samples),
                  first_pair_before_100m_fix_s=stats([r['first_pair'] for r in samples if r['early_count']]),
                  lead_to_100m_fix_s=stats([r['first'][100]-r['first_pair'] for r in samples
                                            if r['early_count'] and 100 in r['first']]),
                  gps_l1_pair_windows=sum(bool(r['pairs']) for r in samples),
                  pair_windows_with_prior_orbits=sum(bool(r['matched']) for r in samples),
                  matched_pair_windows_without_100m_fix=sum(bool(r['matched']) and 100 not in r['first'] for r in samples),
                  difference_only_epochs=sum(r['differences'] for r in samples),
                  pair_windows_without_100m_fix=sum(bool(r['pairs']) and 100 not in r['first'] for r in samples))
    if stationary:
        result['stationary_pre_fix'] = checks
    if nearby is not None:
        result['near_seed_pre_fix'] = nearby_checks
    # Counterfactual request budgets. Empty callbacks show that the measurement
    # listener is running. Silence alone is insufficient to cut a request short.
    seconds = width / 1e9
    costs = []
    hits = lost_pairs = 0
    for r in samples:
        deadline = seconds
        if (r['empty'] >= 2 and (r['signal'] is None or r['signal'] >= 5)
                and r['first'].get(1000, seconds) >= 5):
            deadline = min(deadline, 5)
        first = r['first'].get(25, seconds)
        hits += first < deadline
        lost_pairs += deadline < seconds and bool(r['pairs'])
        costs.append(min(deadline, first))
    result['budget_replay'] = dict(full_s=seconds*len(samples),
                                   stop_on_25m_s=round(sum(r['first'].get(25, seconds) for r in samples), 2),
                                   also_stop_empty_at_5s_s=round(sum(costs), 2),
                                   retained_25m_windows=hits, empty_cut_pair_windows=lost_pairs)
    if len(samples) >= 2 and all(r['charge'] is not None and not r['charging'] for r in samples):
        result['whole_phone_delta_mah'] = round((samples[0]['charge']-samples[-1]['charge'])/1000, 3)
        result['gauge_interval_s'] = round(sum(intervals), 2)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('phone', type=Path)
    parser.add_argument('--trial', action='store_true', help='read an actual short GPS test')
    parser.add_argument('--seed', type=Path, help='seed a trial with navigation messages from an earlier phone log')
    parser.add_argument('--stationary', action='store_true',
                        help='compare early raw ranges with a later fix in each stationary request (NumPy)')
    parser.add_argument('--near-seed', action='store_true',
                        help='check early pairs near the earlier recording site against its median position')
    parser.add_argument('--compare-refresh', action='store_true',
                        help='compare one-minute orbit refresh schedules on a continuous recording')
    parser.add_argument('--ride', type=Path, action='append')
    parser.add_argument('--window-utc', nargs=2, type=instant, metavar=('START', 'END'))
    parser.add_argument('--spacing-s', type=int, default=600)
    parser.add_argument('--duration-s', type=int, default=15)
    args = parser.parse_args()
    if args.compare_refresh and (args.trial or args.duration_s != 15 or args.spacing_s < 60):
        parser.error('compare refreshes on a continuous recording with 15 s requests at least a minute apart')
    if args.stationary and not args.trial:
        parser.error('use --stationary with --trial')
    if args.near_seed and not args.seed:
        parser.error('use --near-seed with --trial and --seed')
    if args.seed and not args.trial:
        parser.error('use --seed with --trial')
    if args.trial and (args.ride or args.window_utc):
        parser.error('use --trial with one short GPS test recording')
    if not args.trial and not (args.ride and args.window_utc):
        parser.error('supply --trial or both --ride and --window-utc')
    try:
        with args.phone.open('rb') as f:
            if args.trial:
                if args.seed:
                    nearby = None
                    if args.near_seed:
                        points = reference(args.seed, 25)
                        if not points:
                            raise ValueError('supply seed fixes with height and a radius of 25 m or less')
                        nearby = tuple(map(median, zip(*points.values())))
                    with args.seed.open('rb') as seed:
                        result = trial(checkpoints(f), checkpoints(seed), stationary=args.stationary, nearby=nearby)
                else:
                    result = trial(checkpoints(f), stationary=args.stationary)
            else:
                start, end = args.window_utc
                if not (start < end and 10 < args.duration_s <= args.spacing_s):
                    parser.error('specify an increasing time window and 10 < duration <= spacing')
                sky = []
                gaps, requests = plan(badge_sessions(args.ride), start, end,
                                      spacing_s=args.spacing_s, duration_s=args.duration_s,
                                      sky=sky if args.compare_refresh else None)
                result = replay(checkpoints(f), gaps, requests, start, end, refresh=args.compare_refresh, sky=sky)
        print(json.dumps(result, indent=2, allow_nan=False))
    except (OSError, KeyError, TypeError, ValueError, ImportError, zlib.error) as error:
        parser.exit(1, f'{error}\n')


if __name__ == '__main__':
    main()
