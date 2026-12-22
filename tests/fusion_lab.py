#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Replay observed inputs against independent positions on the SD badge engine."""
import argparse
from collections import Counter, defaultdict
from math import isfinite
from pathlib import Path
from statistics import fmean
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'ridebook'))
from decode_flight import ROW, slots
from phone_gnss import badge_sessions, badge_time_ms, nearest, project
from phone_forecast import read_fixes
from score_cloud import phone_inputs, R68
from utc_windows import instant


# Each mask removes a source from the badge input stream. All cases retain the
# rider's choices. RF observations supply the timing for the shadow panels.
MASKS = ('all', 'no-badge', 'no-phone', 'no-network', 'no-ranges', 'no-rate', 'no-shadows', 'no-counts', 'no-rf')


FIELD = MASKS[1:] + ('no-velocity', 'no-queue', 'graph-only', 'turns', 'reverse-turns', 'no-graph-ranges', 'wide-gps',
                      'timed-cycle', 'local-cycle', 'cycle', 'search-cycle', 'split-cycle', 'quality', 'search', 'split',
                      'in-search', 'one-burst', 'continuous-imu',
                      'burst-control', 'arrival-order', 'probe-only', 'accelerometer',
                      'prior-boarding', 'bearing', 'reverse-bearing', 'no-rolling', 'rolling', 'inverse', 'motion-neutral')


class ReceiptClock:
    """Map a live sampling tick to UTC using the latest earlier Assist exchange."""
    def __init__(self, adjustments=None):
        self.offset = None
        self.adjustments = adjustments or {}

    def observe(self, r):
        if r.kind == 13:
            self.offset = None
        elif (r.kind == 19 and r.utc and r.flags & 3 != 3 and not r.flags & 128
              and r.age_ms <= 0x7fffffff and 0 <= r.measured_chain_or_unused_m < 1000):
            shift = self.adjustments.get(r.receiver_tod_ms, 0)
            self.offset = r.utc*1000+r.measured_chain_or_unused_m+r.age_ms-r.ms+shift

    def time(self, r):
        return r.ms+self.offset if self.offset is not None else r.utc*1000+r.receiver_tod_ms


def motion_rows(records, turns, counts, sync=False, adjustments=None):
    """Use a prior clock sample and wait for delivery. Drop spans across a discontinuity."""
    turns = iter(turns)
    pending = next(turns, None)
    origin = floor = boot = prior = endpoint = None
    clock = ReceiptClock(adjustments)
    for i, row in enumerate(records):
        if not row or (boot is not None and boot != row.boot):
            raise ValueError('Use one intact badge boot at a time')
        boot = row.boot
        if sync:
            clock.observe(row)
        if row.kind in (5, 13) or row.kind == 4 and row.flags & (1 | 32 | 64):
            origin = floor = None
        # Type 24 is a live sampling clock. A type 1 receiver tick can be
        # several minutes old, and an SD page can contain delayed rows.
        if row.kind != 24 or not row.utc or row.receiver_tod_ms >= 1000:
            continue
        now = clock.time(row)
        if origin is None or abs(now-row.ms-origin) > 1000:
            counts['clock_spans'] += 1
            endpoint = None
            floor = now
        origin = now-row.ms
        while pending and pending[2] <= now:
            start, end, ready, *values = pending
            if (not start < end <= ready or (prior is not None and ready < prior)
                    or not all(isfinite(x) for x in values)):
                raise ValueError('Check motion delivery order and measurements')
            prior = ready
            if start < floor or start < origin:
                counts['across_boundary'] += 1
            else:
                # A new clock sample can shift the same boundary by a few
                # milliseconds. Map each shared endpoint once, in order.
                tick = endpoint[1] if endpoint and start == endpoint[0] else start-origin
                if tick >= end-origin:
                    counts['clock_overlap'] += 1
                else:
                    counts['delivered'] += 1
                    endpoint = end, end-origin
                    yield i, ready-origin, tick, end-origin, *values
            pending = next(turns, None)
    counts['after_clock'] += int(pending is not None) + sum(1 for _ in turns)


def rolling_stream(rows, sensors, monitor, requests):
    """Use Sidecar summaries directly, or simulate a 20 ms sensor from the raw stream."""
    from imu_events import Block, STEP, blocks

    def raw():
        for r in rows:
            kind = r['type']
            if kind != 'motion':
                sensors.observe(r)
            if kind == 'rolling':
                b = Block(r['startNs'], r['readyNs'], r['vibration'], r['bounce'], r['swing'])
                if (b.ready < b.start+STEP or not isfinite(b.bounce+b.swing) or min(b.bounce, b.swing) < 0
                        or (monitor and (b.start < monitor[-1].start+STEP or b.ready < monitor[-1].ready))):
                    raise ValueError('Check the rolling intervals and their callback times')
                monitor.append(b)
            elif kind == 'assistRequest':
                requests[r['id']] = r['bootNs']
            elif kind == 'motion' and r['sensor'] == 'accel':
                vector = tuple(r.get(k) for k in ('x', 'y', 'z'))
                if all(v is not None and isfinite(v) for v in vector):
                    yield r['elapsedNs'], r['bootNs'], vector

    samples = list(blocks(raw(), 20_000_000))
    if samples and monitor:
        raise ValueError('Use one source of rolling measurements')
    return monitor or samples


def rolling_intervals(series, origin, windows, batch_ms=0, contacts=None, *,
                      timer_s=0, on_change=False, backlog_s=None):
    from bisect import bisect_left
    from dataclasses import replace
    from imu_events import S, STEP, alerts, signals
    if not series or origin is None or batch_ms < 0:
        raise ValueError('Check the recording, elapsed clock and batch interval')
    scheduled = timer_s or on_change
    if (timer_s < 0 or (scheduled and contacts is not None)
            or (backlog_s is not None and (not scheduled or backlog_s <= 0))):
        raise ValueError('Check the motion schedule and history length')

    epoch = series[0].start

    def grid(t, period):
        return epoch + ((t-epoch+period-1)//period)*period

    if batch_ms:
        series = [replace(b, ready=grid(b.ready, batch_ms*1_000_000)) for b in series]
    if scheduled:
        # Simulate the phone's trailing alert on the full recording. Only
        # the individual blocks go into the filter, once each, in order.
        triggers = {t for _, t in alerts(series, 'adjusted', 7, .3)} if on_change else set()
        if timer_s:
            triggers.update(grid(b.ready, timer_s*S) for b in series)
        contacts = sorted(triggers)
        history = (backlog_s or 600)*S

    for row in series:
        start = (origin+row.start)//1_000_000
        end = (origin+row.start+STEP)//1_000_000
        if not any(lo <= start and end < hi for lo, hi in windows):
            continue
        ready = row.ready
        if contacts is not None:
            i = bisect_left(contacts, ready)
            if i == len(contacts):
                return
            if scheduled and contacts[i]-row.start >= history:
                continue
            ready = contacts[i]+(3 if scheduled else 1)*S
        yield start, end, (origin+ready+999999)//1_000_000, 0, 0, -1, 0, signals(row)['adjusted']


def motion(args):
    from assist_timing import MotionInputs
    from phone_gnss import replay_rows
    if (args.contacts or args.batch_s or args.timer_s or args.on_change or args.backlog_s is not None) and not args.rolling:
        raise ValueError('Use --rolling for delivery comparisons')
    if args.in_search and (args.rolling or args.joint):
        raise ValueError('Use whole train intervals for rolling evidence')
    sensors = MotionInputs(args.joint)
    windows = intervals(args)
    counts = Counter()
    with args.phone.open('rb') as stream:
        if args.rolling:
            monitor = []
            requests = {}
            series = rolling_stream(replay_rows(stream), sensors, monitor, requests)
            if monitor and args.batch_s:
                raise ValueError('Use the recorded monitor callback times')
        else:
            for row in replay_rows(stream):
                sensors.observe(row)
    # Requests-only recordings can use the clock in a reply.
    offsets = sensors.receipt_offsets() if args.sync_receipts else None
    if args.rolling:
        contacts = sorted(t for k, t in requests.items() if k in sensors.replies) if args.contacts else None
        turns = rolling_intervals(series, sensors.origin, windows, args.batch_s*1000, contacts,
                                  timer_s=args.timer_s, on_change=args.on_change, backlog_s=args.backlog_s)
    else:
        turns = sensors.turns(windows, dynamics=args.activity, searches_only=args.in_search)
    for sample in motion_rows(slots(badge_sessions([args.ride])), turns, counts, args.sync_receipts, offsets):
        if args.rolling or args.joint:
            print(sample[0], 'R' if args.joint else 'S', sample[-1], *sample[1:-1])
        else:
            print(*sample)
    if args.joint:
        counts['rolling_blocks'] = sensors.scored
        if not sensors.scored:
            raise ValueError('Supply complete accelerometer intervals for --joint')
    print(dict(counts), file=sys.stderr)
    if not counts['delivered']:
        raise ValueError('No paired phone motion')


def targets(data, fixes, windows, counts, sync=False):
    """Use only the sampling clock of a stored forecast, even when it had no marker."""
    times = sorted(fixes)
    shared, seen, boot = phone_inputs(data), set(), None
    clock = ReceiptClock()
    for i, r in enumerate(slots(data)):
        if not r or (boot is not None and r.boot != boot):
            raise ValueError('Use one intact badge boot at a time')
        boot = r.boot
        if sync:
            clock.observe(r)
        counts[f'row_{r.kind}'] += 1
        if r.kind == 19 and r.flags & 32:
            counts['reported_ranges_used'] += max(0, r.delay_s)
            counts['reported_phone_skies'] += r.spread_m if r.spread_m < 65535 else 0
        if r.kind == 27:
            counts[f'codes_status_{r.flags}'] += 1
        if r.kind != 24 or not r.utc or r.receiver_tod_ms >= 1000:
            continue
        stamp = clock.time(r)
        leg = next((j for j, (a, b) in enumerate(windows) if a <= stamp < b), None)
        if leg is None:
            continue
        u = nearest(times, stamp)
        a, b = windows[leg]
        if u is None or abs(u-stamp) > 750 or not a <= u < b:
            counts['no_reference'] += 1
            continue
        f = fixes[u]
        if u in shared or f.get('shared'):
            counts['exposed'] += 1
            continue
        if u in seen:
            counts['repeat'] += 1
            continue
        x, y = project(f['lon'], f['lat'])
        sigma = f['accuracyM']/R68
        if not isfinite(x+y+sigma) or sigma <= 0:
            raise ValueError('Invalid reference')
        seen.add(u)
        counts['paired'] += 1
        yield i, leg, stamp, x, y, sigma


def intervals(args):
    windows = [(instant(a), instant(b)) for a, b in args.window]
    if any(a >= b for a, b in windows) or any(b > c for (_, b), (c, _) in zip(windows, windows[1:])):
        raise ValueError('Use disjoint train windows in time order')
    return windows


def vector_counts(records, windows):
    # Diagnostic only. Sort by measurement time within a leg, including
    # late deliveries. Keep the two receivers and different boots apart.
    segments, counts = defaultdict(dict), defaultdict(Counter)
    boundary = 0
    for r in records:
        if not r or r.kind == 5 or (r.kind == 4 and r.flags & (32 | 64)):
            boundary += 1
        elif r.kind == 1 and r.utc:
            t = badge_time_ms(r)
            leg = next((i for i, (a, b) in enumerate(windows) if a <= t < b), None)
            if leg is not None:
                key = 'phone' if r.flags & 64 else 'badge'
                row = segments[r.boot, boundary, leg, key]
                moving = 0 <= r.course_deg < 360 and r.measured_dmps > 0
                row[t] = moving or row.get(t, False)
    for (_, _, _, key), samples in segments.items():
        prev, s = None, counts[key]
        s['fixes'] += len(samples)
        for t in sorted(samples):
            if samples[t]:
                s['vectors'] += 1
                if prev is not None:
                    gap = t-prev
                    s['up_to_5s' if gap <= 5000 else '5_to_15s' if gap <= 15000 else 'over_15s'] += 1
                prev = t
    return counts


def vectors(args):
    counts = vector_counts(slots(badge_sessions(args.ride)), intervals(args))
    for receiver in ('badge', 'phone'):
        print(receiver, dict(counts[receiver]))


def prepare(args):
    windows = intervals(args)
    data = badge_sessions([args.ride])
    counts = Counter()
    refs = list(targets(data, read_fixes(args.phone, [], float('inf')), windows, counts, args.sync_receipts))
    print(dict(counts), file=sys.stderr)
    if len(data) != ROW.size * sum(v for k, v in counts.items() if k.startswith('row_')):
        raise ValueError('Remove erased slots before replay')
    if not refs and not args.audit:
        raise ValueError('Use --audit to replay without scoring')
    with args.output.open('xb') as f:
        f.write(data)
    for ref in refs:
        print(*ref)


def group(age):
    if age < 0:
        return 'unanchored'
    for limit, name in [(10000, '<10s'), (60000, '10-59s'), (300000, '60-299s'), (600000, '300-599s')]:
        if age < limit:
            return name
    return '600s+'


def metrics(values):
    return [fmean(s for s, _ in values), *(100*fmean(r <= p for _, r in values) for p in (.5, .8, .9, .95))]


def phase_at(utc, holds):
    # Labels enter only after scoring. A nearby restart takes priority
    # over the approach to a second stop. Count each forecast once.
    for name, before, after in (('hold', 0, 0), ('restart', 0, 120000), ('approach', 60000, 0)):
        for i, (start, end) in enumerate(holds):
            if start-before <= utc < end+after:
                return name, f'{name}-{i+1}'
    return ('elsewhere',)


def paired(lines, baseline='all', holds=()):
    arms, rows, counts = [], defaultdict(dict), Counter()
    states, samples = defaultdict(dict), defaultdict(list)
    for line in lines:
        fields = line.split()
        if fields and fields[0] == 'State':
            _, name, _, utc, manual, transfer, *_ = fields
            mode = 'transfer' if int(transfer) else 'manual' if int(manual) else 'automatic'
            states[int(utc)][name] = mode
        if fields and fields[0] == 'Received':
            _, name, leg, request, fix, *_ = fields
            samples[name].append((leg, request, fix))
        if not fields or fields[0] != 'Recorded':
            continue
        _, name, leg, utc, age, status, *rest = fields
        if not all(token in FIELD for token in name.split('+')) and name not in MASKS + ('pace', 'platform', 'combined', 'temper', 'mild', 'flat', 'wait', 'leave', 'empirical', 'tree', 'adaptive', 'half', 'quarter',
                                'instant', 'persistent', 'clearance', 'window', 'splits', 'stations', 'portals',
                                'light', 'shared', 'queue', 'late', 'junction', 'delayed', 'tracks',
                                'course', 'strong', 'opposite', 'bends', 'mirror', 'neutral',
                                'arrival', 'passing', 'darwin', 'gentle', 'no-trend', 'relative', 'increment', 'restriction'):
            raise ValueError('Unknown comparison')
        if name not in arms:
            arms.append(name)
        row = rows[int(leg), int(utc)]
        if name in row:
            raise ValueError('Repeating a target')
        if status == 'missing':
            counts[name] += 1
            row[name] = None
        else:
            if status not in ('0', '1'):
                raise ValueError('Bad forecast')
            row[name] = (int(age), int(status), float(rest[0]), float(rest[1]))
    if 'all' not in arms:
        raise ValueError('Supply the full replay')
    if baseline not in arms:
        raise ValueError('Missing comparison baseline')
    if any(samples[arm] != samples['all'] for arm in arms):
        raise ValueError('Different phone samples in the search trials')
    groups = defaultdict(list)
    for (leg, utc), row in rows.items():
        if states and (set(states[utc]) != set(arms) or len(set(states[utc].values())) != 1):
            raise ValueError('Different rider choices in the search trials')
        if set(row) != set(arms):
            raise ValueError('Unpaired observations')
        for control in ('neutral', 'burst-control', 'motion-neutral'):
            if control in row and row['all'] != row[control]:
                raise ValueError('Neutral control changed the GPS forecast')
        # A receiver ablation can remove nearly all predictions. Keep the
        # remaining paired comparisons independent of that loss of coverage.
        for arm in arms:
            a, b = row[baseline], row[arm]
            if a is None or b is None:
                counts[arm+'-unpaired'] += 1
                continue
            scope = 'partial' if a[1] or b[1] else 'complete'
            keys = ['all', group(a[0]), f'leg-{leg}']
            if holds:
                phases = phase_at(utc, holds)
                keys.extend(phases)
                keys.append(phases[0]+'-'+group(a[0]))
            # The scheduler can shift the whole train of requests. A
            # fresh control fix can coincide with a stale trial fix.
            if 'junction' in arms or 'window' in arms:
                if a[0] == b[0]:
                    keys.append('same-time')
                elif min(a[0], b[0]) < 0:
                    keys.append('one-anchor')
                else:
                    keys.append('control-newer' if a[0] < b[0] else 'trial-newer')
                if group(a[0]) == group(b[0]):
                    keys.append('both-' + group(a[0]))
            if states:
                keys.append(states[utc]['all'])
            for key in keys:
                groups[arm, scope, key].append((a[2:], b[2:]))
    return groups, counts


def checked_requests(lines, costs, activity=None):
    """Check each scheduler history before pooling independent starts."""
    starts, seen = defaultdict(list), set()
    trials = defaultdict(dict)
    for line in lines:
        fields = line.split()
        if fields[:1] == ['Activity']:
            _, arm, leg, *values = fields
            searches, probes, offered, applied, local, invalid, skipped, duration = map(int, values)
            used = applied + local + skipped
            if (arm in trials[leg] or probes > searches or min(map(int, values)) < 0
                    or (probes and arm not in ('one-burst', 'burst-control', 'probe-only'))
                    or (arm == 'burst-control' and (used or invalid > offered))
                    or (arm != 'burst-control' and used + invalid != offered)):
                raise ValueError('Invalid activity counts')
            trials[leg][arm] = searches, duration, offered
            if activity is not None:
                activity[arm].update(searches=searches, probes=probes, offered=offered, applied=applied,
                                     local=local, invalid=invalid, skipped=skipped, duration_ms=duration)
        elif fields[:1] == ['Start']:
            _, leg, arm, stamp = fields
            history = starts[leg, arm]
            if history and int(stamp) - history[-1] < 615000:
                raise ValueError('Search overlaps the previous window or cooldown')
            history.append(int(stamp))
        elif fields[:1] == ['Cost'] and len(fields) == 7:
            _, leg, arm, *values = fields
            requests, fixes, checks, offers = map(int, values)
            if ((leg, arm) in seen or len(starts.pop((leg, arm), ())) != requests
                    or fixes > requests or min(requests, fixes, checks, offers) < 0):
                raise ValueError('Invalid request counts')
            seen.add((leg, arm))
            costs[int(arm)].update(searches=requests, fixes=fixes, checks=checks, holds=offers)
        yield line
    if starts:
        raise ValueError('Missing request counts')
    for runs in trials.values():
        if (set(runs) != {'in-search', 'one-burst', 'burst-control', 'continuous-imu', 'arrival-order', 'probe-only'}
                or len({v[:2] for v in runs.values()}) != 1
                or runs['in-search'] != runs['arrival-order']):
            raise ValueError('Unpaired activity schedules')


def report(args):
    def lines(paths):
        for path in paths:
            # Candidate labels use the badge's single-byte character set.
            with path.open(encoding='latin-1') as stream:
                yield from stream
    groups, missing, costs = defaultdict(list), Counter(), defaultdict(Counter)
    activity = defaultdict(Counter)
    holds = intervals(args)
    runs = [[path] for path in args.outputs] if args.pool else [args.outputs]
    for run in runs:
        part, counts = paired(checked_requests(lines(run), costs, activity), args.baseline, holds)
        missing.update(counts)
        for key, values in part.items():
            groups[key].extend(values)
    print('Missing', dict(missing))
    for arm, counts in sorted(costs.items()):
        print('Requests', arm, dict(counts))
    for arm, counts in sorted(activity.items()):
        print('Motion', arm, dict(counts))
    print('arm scope group n |', args.baseline, 'energy_m coverage% 50/80/90/95 | comparison')
    for (arm, scope, key), rows in sorted(groups.items()):
        print(arm, scope, key, len(rows), *(tuple(round(x, 2) for x in metrics(v)) for v in zip(*rows)))


def mobility(args):
    from check_europe_badge import mobility_samples
    sys.stdout.buffer.writelines(mobility_samples(args.ride, args.start, args.end))


def rest_scores(lines):
    experiments = {'Rest': ('field', 'white', 'drift', 'repeat'), 'Stand': ('field', 'wait', 'leave', 'neutral', 'empirical')}
    arms = None
    rows, groups, counts = defaultdict(dict), defaultdict(list), Counter()
    for line in lines:
        r = line.split()
        if not r or r[0] not in experiments:
            continue
        if arms and arms != experiments[r[0]]:
            raise ValueError('Mixed rest experiments')
        arms = experiments[r[0]]
        _, mode, arm, stamp, age, _, _, status, *other = r
        row = rows['automatic' if mode == '0' else 'between', stamp, int(age)]
        name = arms[int(arm)]
        if name in row:
            raise ValueError('Duplicate rest prediction')
        if status == 'missing':
            counts[name] += 1
            row[name] = None
        else:
            row[name] = (int(status), float(other[0]), float(other[1]))
    if not rows:
        raise ValueError('No rest predictions')
    # Stand logs before the public-stop trial ended with the neutral arm.
    if arms == experiments['Stand'] and not any('empirical' in row for row in rows.values()):
        arms = arms[:-1]
    for (mode, _, age), row in rows.items():
        if len(row) != len(arms):
            raise ValueError('Missing rest comparison')
        if 'neutral' in row and row['neutral'] != row['field']:
            raise ValueError('Rest control changed')
        if None in row.values():
            counts['any'] += 1
            continue
        scope = 'partial' if any(r[0] for r in row.values()) else 'complete'
        for key in ('all', f'{age}s'):
            for arm in arms:
                groups[mode, scope, key, arm].append(row[arm][1:])
    return groups, counts


def rest(args):
    with args.output.open() as f:
        groups, counts = rest_scores(f)
    print('Missing', dict(counts))
    print('mode scope age model n energy_m coverage% 50/80/90/95')
    for keys, values in sorted(groups.items()):
        print(*keys, len(values), *(round(x, 2) for x in metrics(values)))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    cmd = parser.add_subparsers(required=True)
    p = cmd.add_parser('prepare')
    p.add_argument('ride', type=Path)
    p.add_argument('output', type=Path, help='New private file for the validated input rows')
    p.add_argument('--window', nargs=2, action='append', required=True)
    p.add_argument('--phone', type=Path, action='append', default=[])
    p.add_argument('--audit', action='store_true')
    p.add_argument('--sync-receipts', action='store_true')
    p.set_defaults(fn=prepare)
    p = cmd.add_parser('motion')
    p.add_argument('ride', type=Path)
    p.add_argument('phone', type=Path)
    p.add_argument('--window', nargs=2, action='append', required=True)
    p.add_argument('--sync-receipts', action='store_true')
    signal = p.add_mutually_exclusive_group()
    signal.add_argument('--activity', action='store_true', help='Add vibration and horizontal acceleration')
    signal.add_argument('--rolling', action='store_true', help='Use Sidecar rolling evidence')
    signal.add_argument('--joint', action='store_true', help='Pair gyro turns with rolling evidence')
    p.add_argument('--batch-s', type=int, default=0, help='Group raw accelerometer receipts on this grid')
    p.add_argument('--contacts', action='store_true', help='Deliver one second after the next answered Assist request')
    p.add_argument('--timer-s', type=int, default=0, help='Simulate delivery three seconds after a periodic contact')
    p.add_argument('--on-change', action='store_true', help='Simulate delivery three seconds after a Sidecar alert')
    p.add_argument('--backlog-s', type=int, help='History at a simulated contact in seconds (default: 600)')
    p.add_argument('--in-search', action='store_true', help='Batch only samples inside completed phone GPS searches')
    p.set_defaults(fn=motion)
    p = cmd.add_parser('vectors')
    p.add_argument('ride', nargs='+', type=Path)
    p.add_argument('--window', nargs=2, action='append', required=True)
    p.set_defaults(fn=vectors)
    p = cmd.add_parser('mobility')
    p.add_argument('ride', type=Path)
    p.add_argument('start')
    p.add_argument('end')
    p.set_defaults(fn=mobility)
    p = cmd.add_parser('rest')
    p.add_argument('output', type=Path)
    p.set_defaults(fn=rest)
    p = cmd.add_parser('report')
    p.add_argument('outputs', nargs='+', type=Path)
    p.add_argument('--hold', nargs=2, dest='window', action='append', default=[], metavar=('STOP', 'RESTART'),
                   help='Report the minute before a stop, the hold and the next two minutes in UTC')
    p.add_argument('--pool', action='store_true', help='Pair each request offset separately, then pool the scores')
    p.add_argument('--baseline', default='all', help='Use this arm for pair availability and fix age')
    p.set_defaults(fn=report)
    args = parser.parse_args()
    args.fn(args)
