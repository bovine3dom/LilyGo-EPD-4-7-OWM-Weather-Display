#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build a private, time-ordered input file for the Assist timing replay."""
import argparse
from bisect import bisect_right
from collections import Counter, defaultdict
import json
from math import isfinite
from pathlib import Path
from statistics import fmean
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools' / 'ridebook'))
from decode_flight import slots
from phone_gnss import badge_time_ms, replay_rows
from phone_sensors import SensorLog
from course_proxy import CourseProxy
from utc_windows import instant


def observations(stream, sensors=None, quality=False):
    seen = set()
    for r in replay_rows(stream):
        if r['type'] == 'start' and r.get('requestsOnly'):
            raise ValueError('Use a continuous recording')
        if sensors is not None:
            sensors.observe(r)
        if r['type'] != 'fix' or r.get('mock'):
            continue
        utc = r['utcMs']
        radius = r.get('accuracyM')
        if utc in seen or radius is None or not isfinite(radius) or radius <= 0:
            continue
        seen.add(utc)
        # Android elapsed time is independent of handset wall clock changes.
        delivered = utc + max(0, (r['bootNs'] - r['elapsedNs'] + 999999) // 1000000)
        speed, angle = r.get('speedMps'), r.get('bearingDeg')
        speed = speed if speed is not None and isfinite(speed) else -1
        angle = angle if angle is not None and isfinite(angle) and 0 <= angle <= 360 else -1
        fix = (utc, delivered, round(r['lat']*1e7), round(r['lon']*1e7), radius, speed, angle)
        if quality:
            fix += (r.get('speedSigmaMps', -1) if speed >= 0 else -1,
                    r.get('bearingSigmaDeg', -1) if angle >= 0 else -1)
        yield fix


def rolling_block(start, ready, rows, period):
    """Match the accelerometer to one complete gyro interval. Each bin gets its first sample."""
    from imu_events import STEP, S, measure, signals
    samples = []
    previous = start
    for t, _, _, vector, *_ in rows:
        if t >= start+STEP:
            break
        if t-previous > S//10:
            return None
        previous = t
        if not period or not samples or (t-start)//period != (samples[-1][0]-start)//period:
            samples.append((t, vector))
    if start+STEP-previous <= S//10 and (block := measure(start, ready, samples)):
        return signals(block)['adjusted']
    return None


class MotionInputs:
    """Align the monotonic sensor clock to the first non-reference GPS timestamp."""
    def __init__(self, joint=False):
        self.log = SensorLog([], self.rolling if joint else None)
        self.joint = joint
        self.scored = 0
        self.origin = None
        self.searches = []
        self.replies = {}

    @staticmethod
    def rolling(start, ready, rows):
        return rolling_block(start, ready, rows, 20_000_000)

    def observe(self, r):
        if (r['type'] == 'fix' and not r.get('mock') and self.origin is None
                and r['utcMs'] > 0 and r['utcMs'] % 15000 >= 1000):
            self.origin = r['utcMs']*1_000_000 - r['elapsedNs']
        if r['type'] in ('motionStart', 'motion', 'motionEnd'):
            self.log.observe(r)
        if r['type'] == 'assistReply' and r.get('bootNs', 0) > 0:
            if r.get('kind') == 2 and 0 < r.get('startNs', 0) < r.get('endNs', 0):
                self.searches.append((r['startNs'], r['endNs'], max(r['bootNs'], r['endNs'])))
            if 'id' in r and r.get('utcMs', 0) > 0:
                stamp = r['utcMs']*1_000_000 - r['bootNs']
                if self.replies.setdefault(r['id'], stamp) != stamp:
                    self.replies[r['id']] = None  # Ambiguous request ID.

    def receipt_offsets(self):
        # Replies use GPS time for a fix and Android wall time otherwise.
        # Put both on the same elapsed-time axis as the sensor callbacks.
        epochs = {k: v for k, v in self.replies.items() if v is not None}
        if self.origin is None and epochs:
            self.origin = next(iter(epochs.values()))
        return {k: round((self.origin-v)/1_000_000) for k, v in epochs.items()}

    def turns(self, windows, dynamics=False, searches_only=False):
        self.log.finish(False)
        if self.origin is None:
            raise ValueError('Missing phone clock anchor')
        searches = iter(sorted(self.searches))
        current = next(searches, None)
        last = 0
        for burst in self.log.motion:
            for s in burst.get('segments', ()):
                a, b = ((self.origin+s[k])//1_000_000 for k in ('start_ns', 'end_ns'))
                receipt = s['ready_ns']
                if searches_only:
                    while current and current[1] <= s['start_ns']:
                        current = next(searches, None)
                    if not current or s['start_ns'] < current[0] or receipt > current[1]:
                        continue
                    receipt = current[2]
                ready = (self.origin+receipt+999999)//1_000_000
                if b <= a or not any(lo <= a and ready < hi for lo, hi, *_ in windows):
                    continue
                gap = max(s['gyro_max_gap_s'], s['gravity_max_gap_s'])
                if self.joint:
                    last = max(last, ready)
                    score = s.get('rolling')
                    self.scored += score is not None
                    # A partial final interval can retain its turn alone.
                    yield (a, b, last, s['right_deg'], s['transverse_deg'], s.get('acceleration_rms_mps2', -1),
                           gap, 0. if score is None else score)
                elif dynamics:
                    yield (a, b, ready, s['right_deg'], s['transverse_deg'], s.get('acceleration_rms_mps2', -1),
                           max(gap, s.get('accel_max_gap_s', 0)), s.get('vibration_mps2', -1),
                           s.get('horizontal_mps2', -1))
                else:
                    yield (a, b, ready, s['right_deg'], s['transverse_deg'], s.get('acceleration_rms_mps2', -1), gap)


def extract(args):
    if args.joint and args.gap_stride is None:
        raise ValueError('Use --joint with --gap-stride')
    if args.motion_quality and args.automatic is None and not args.joint:
        raise ValueError('Use --motion-quality with --automatic or --joint')
    windows = []
    choices = []
    if args.pinned_offset is not None and (not 0 <= args.pinned_offset < 600 or args.budget
                                           or args.live or args.gap_stride is not None):
        raise ValueError('Use --pinned-offset with 0 to 599 seconds and fixed UTC windows')
    if args.automatic is not None:
        if not 0 <= args.automatic < 600 or args.choices or args.budget or args.live or args.gap_stride is not None:
            raise ValueError('Use --automatic with an offset of 0 to 599 seconds and fixed UTC windows')
    if args.choices:
        for r in slots(args.choices.read_bytes()):
            if not r:
                raise ValueError('Invalid choice record')
            if r.kind == 4 and r.flags & 1 and r.line <= -3 and r.utc:
                choices.append(r)
    for first, last, name in args.leg:
        lo, hi = instant(first), instant(last)
        if lo >= hi or (windows and windows[-1][1] > lo):
            raise ValueError('Use disjoint train intervals in ascending order')
        if args.automatic is not None:
            windows.append((lo, hi, -1, 0, 0, '-'))
        elif name == '@pin':
            selected = [r for r in choices if lo <= 1000*r.utc < hi]
            if len(selected) != 1:
                raise ValueError('Supply one explicit choice in this interval')
            r = selected[0]
            windows.append((1000*r.utc, hi, -3-r.line, r.station, r.date, '-'))
        else:
            windows.append((lo, hi, -1, 0, 0, name))
    if args.order_test and not (args.motion or args.course_proxy):
        raise ValueError('Use --order-test with --motion or --course-proxy')
    if (args.handling or args.gyro_seed is not None) and not args.course_proxy:
        raise ValueError('Use simulated handling and noise with --course-proxy')
    if args.gap_stride is not None:
        if not (args.motion or args.course_proxy or args.joint) or args.order_test:
            raise ValueError('Choose --joint, --motion or --course-proxy for controlled gaps')
        if not 30 <= args.gap_stride <= 86400 or args.gap_stride % 15:
            raise ValueError('Use a stride of 30 to 86400 seconds in steps of 15')
        print('I', args.gap_stride, end=' ')
    if args.offsets:
        print('O', end=' ')
    local = args.receiver_memory or args.gps_noise == 'badge' or args.gps_vectors == 'badge'
    if local:
        if args.budget or args.live or not args.reference:
            raise ValueError('Use --reference for badge inputs and omit the phone search schedule')
        print('R' if args.receiver_memory else 'V' if args.gps_vectors else 'L', end=' ')
    elif args.departure or args.policy or args.dwell or args.platforms or args.gps_noise or args.gps_vectors or args.motion or args.course_proxy or args.joint:
        if not args.budget and not args.gap_stride:
            raise ValueError('Select the first opportunity with --budget')
        design = ('R' if args.joint else 'H' if args.departure else 'J' if args.handling else 'K' if args.course_proxy else 'M' if args.motion else
                  'C' if args.gps_vectors else 'G' if args.gps_noise else 'P' if args.policy else 'F' if args.platforms else 'D')
        print(('B' if args.order_test else '')+design, end=' ')
    if args.automatic is not None:
        print('A', args.warmup * 1000, args.automatic, len(windows))
    elif args.pinned_offset is not None:
        print('P', args.warmup * 1000, args.pinned_offset, len(windows))
    else:
        print(args.warmup * 1000, -1 if args.live else args.budget * 1000, len(windows))
    for lo, hi, table, run, day, name in windows:
        print(lo, hi, table, run, day, json.dumps(name, ensure_ascii=False))

    def inside(t):
        return any(lo <= t < hi for lo, hi, *_ in windows)

    motion = CourseProxy(args.handling, args.gyro_seed) if args.course_proxy else MotionInputs(args.joint) if args.motion or args.joint else None
    with args.phone.open('rb') as stream:
        for obs in observations(stream, motion, args.motion_quality):
            if inside(obs[0]) and not (args.course_proxy and motion.reserved(obs[0])):
                print('Q' if args.motion_quality else 'P', *obs)
    if motion:
        turns = list(motion.turns(windows))
        if not turns:
            raise ValueError('Missing course pairs' if args.course_proxy else 'This interval needs gyroscope and gravity samples')
        if args.joint and not motion.scored:
            raise ValueError('Supply complete accelerometer intervals for --joint')
        for turn in turns:
            print('R' if args.joint else 'K' if args.course_proxy else 'M', *turn)
    # A second receiver gives independent references on the validation ride.
    used = set()
    for path in args.reference:
        for r in slots(path.read_bytes()):
            if not r or r.kind != 1 or r.flags & 64 or r.receiver_tod_ms >= 86400000:
                continue
            t = badge_time_ms(r)
            if inside(t) and t not in used and r.sigma_m and min(r.x_m, r.y_m) > -(1 << 31):
                used.add(t)
                if local:
                    print('L', t, r.x_m, r.y_m, r.sigma_m, r.measured_dmps / 10, r.course_deg)
                else:
                    print('B', t, r.x_m, r.y_m, r.sigma_m)


ARMS = ('none', 'early', 'arr-120', 'arr-90', 'arr-60', 'arr-30', 'arrival', 'arr+30', 'dep+30')
NOISE = ('raw', 'add10', 'add20', 'add40', 'double', 'both10', 'map20', 'map30', 'mem15', 'mem45', 'map20m15', 'device')
MEMORY = ('device', 'p15v6', 'p40v6', 'p40v15', 'p40v40', 'neutral')
MOTION = ('gps', 'searches', 'whole', 'mirrored')
ORDER = MOTION + ('s-batch', 'batch', 'b-mirror', 'b-weak', 'neutral')
VECTORS = ('field', 'course', 'strong', 'opposite', 'bends', 'mirror', 'neutral')
ARM_NAMES = {'Departure': ('as-due', 'arr-30', 'dep+30', 'dep+90', 'wait-60'),
             'Turn': MOTION, 'Course': MOTION, 'Handling': MOTION,
             'OrderTurn': ORDER, 'OrderCourse': ORDER, 'OrderHandling': ORDER,
             'PhoneVector': VECTORS, 'BadgeVector': VECTORS,
             'Memory': MEMORY, 'GPS': NOISE, 'Local': NOISE, 'Score': ARMS, 'Budget': ('as-due', 'hold-90', 'hold-30'), 'Policy': ('previous', 'value'),
             'Dwell': ('original', 'present', 'all-calls', 'traffic'), 'Footprint': ('point', 'spread')}


def diagnose(files, arm):
    """Describe one policy. Group by its own measurement age and station probability."""
    groups = defaultdict(list)
    missing = Counter()
    for stream in files:
        chosen = {}
        for line in stream:
            t = line.split()
            if not t or t[0] not in ARM_NAMES:
                continue
            names = ARM_NAMES[t[0]]
            if arm not in names:
                raise ValueError(f'Use one of {names} with {t[0]}')
            leg, call, i, badge, utc, offset, near, _, age = map(int, t[1:10])
            if names[i] != arm:
                continue
            key, order = (badge, utc), (abs(offset), leg, call)
            if key in chosen and order == chosen[key][0]:
                raise ValueError('Duplicate score')
            if key not in chosen or order < chosen[key][0]:
                chosen[key] = order, near, age, t[10:]
        if not chosen:
            raise ValueError('No references')
        for (badge, _), ((_, leg, _), near, age, row) in chosen.items():
            receiver = 'badge' if badge else 'phone'
            if len(row) == 1:
                missing[receiver, row[0]] += 1
                continue
            if len(row) != 10:
                raise ValueError('Run the replay with directional diagnostics')
            partial, es, rank, seq, along, cross, wait, speed, distance, sigma = map(float, row)
            scope = 'partial' if partial else 'complete'
            where = 'station' if near else 'away'
            band = '<60s' if age < 60000 else '60-299s' if age < 300000 else '300-599s' if age < 600000 else '600s+'
            phase = 'wait' if wait >= .8 else 'run' if wait <= .2 else 'mixed'
            geometry = 'unmapped' if not isfinite(distance) else 'far' if distance > max(100, 3*sigma) else 'near'
            buckets = ['all', band, where, f'{where}/{band}', f'{where}/{phase}', f'curve/{geometry}']
            if near:
                buckets.append(f'call/{leg}.{int(seq)}')
            for group in buckets:
                groups[receiver, scope, group].append((es, rank, along, cross, geometry, speed))
    print('Arm:', arm, 'Missing:', dict(missing))
    print('receiver scope group n mean_ES_m coverage_50/80/90/95 outside90 behind ahead side far stopped moving')
    for key, rows in sorted(groups.items()):
        cover = '/'.join(f'{100*fmean(r[1] <= p for r in rows):.1f}' for p in (.50, .80, .90, .95))
        # Count directional failures only among radial misses. A point can
        # be in the tails of both projections, or in neither tail.
        tail = Counter()
        for _, rank, along, cross, geometry, speed in rows:
            if rank > .90:
                tail['outside'] += 1
                tail['behind'] += along < .05
                tail['ahead'] += along > .95
                tail['side'] += cross < .05 or cross > .95
                tail['far'] += geometry == 'far'
                tail['stopped'] += 0 <= speed < 1
                tail['moving'] += speed >= 5
        print(*key, len(rows), f'{fmean(r[0] for r in rows):.2f}', cover,
              *(tail[k] for k in ('outside', 'behind', 'ahead', 'side', 'far', 'stopped', 'moving')))


def recorded_replies(rows):
    # Type 19 timestamps the measurement. Add the age at delivery to
    # reconstruct the time the badge started its next cooldown. The low
    # two flag bits distinguish final Locate replies from cache transfers.
    replies = []
    for r in rows:
        if not r:
            raise ValueError('Invalid reply log')
        if r.kind == 19 and r.flags & 3 == 2 and r.utc:
            stamp = r.utc * 1000 + r.measured_chain_or_unused_m + r.age_ms
            replies.append((stamp, bool(r.flags & 8)))
    return sorted(replies)


def overlap(replies, times):
    counts = Counter()
    for t in times:
        index = bisect_right(replies, (t, True)) - 1
        if index < 0 or t - replies[index][0] >= 600000:
            counts['outside'] += 1
        elif replies[index][1]:
            counts['position'] += 1
        else:
            counts['other'] += 1
    return counts


def compare(pairs, policy):
    """Pair two builds on identical references and the same request rule."""
    mode = 'Policy' if policy in ARM_NAMES['Policy'] else 'Budget'
    index = ARM_NAMES[mode].index(policy)
    for i, pair in enumerate(pairs):
        if i:
            yield 'Scenario'
        for build, stream in enumerate(pair):
            found = False
            for line in stream:
                row = line.split()
                if not row:
                    continue
                if row[0] == 'Cost' and int(row[2]) == index:
                    row[2] = str(build)
                elif row[0] == mode and int(row[3]) == index:
                    found = True
                    row[0], row[3] = 'Compare', str(build)
                else:
                    continue
                yield ' '.join(row)
            if not found:
                raise ValueError(f'No {mode} references in pair {i+1}, build {build}')


def summarize(lines, replies=None, comparison=None):
    # Match each reference across all arms. Attribute overlapping windows to
    # the closest predicted arrival, with the earlier call as a tie breaker.
    observations = defaultdict(dict)
    counts, costs, turns = Counter(), Counter(), Counter()
    labels, scenario, design = None, 0, None
    for line in lines:
        tokens = line.split()
        if not tokens:
            continue
        if tokens[0] == 'Scenario':
            scenario += 1
        if tokens[0] in ('Leg', 'Skipped', 'Call', 'Absent', 'Unseeded'):
            counts[tokens[0]] += 1
        if tokens[0] == 'VectorPairs':
            counts['pairs_applied'] += int(tokens[2])
            counts['pairs_unavailable'] += int(tokens[3])
        if tokens[0] == 'Turns':
            for k, value in zip(('applied', 'no_path', 'grid_change', 'overlap', 'invalid'), tokens[2:], strict=True):
                turns[int(tokens[1]), k] += int(value)
        if tokens[0] == 'Cost':
            _, arm, requests, hits, held = map(int, tokens[1:])
            costs[arm, 'requests'] += requests
            costs[arm, 'positions'] += hits
            costs[arm, 'held'] += held
        names = ('before', 'after') if tokens[0] == 'Compare' else ARM_NAMES.get(tokens[0])
        if not names:
            continue
        if design and design != tokens[0]:
            raise ValueError('Compare the same policies in each leg')
        design, labels = tokens[0], names
        leg, call, arm, badge, utc, offset, near, sent, age = map(int, tokens[1:10])
        outcome = None if len(tokens) == 11 else (int(tokens[10]), float(tokens[11]), float(tokens[12]))
        item = observations[scenario, badge, utc].setdefault((abs(offset), leg, call, offset, near), {})
        if arm in item:
            raise ValueError('Duplicate score')
        item[arm] = (age, sent, outcome)
    if not observations:
        raise ValueError('No references')
    groups = defaultdict(list)
    misses = Counter()
    station_times = set()
    for (_, badge, utc), candidates in observations.items():
        key = min(candidates)
        _, leg, call, offset, near = key
        arms = candidates[key]
        if set(arms) != set(range(len(labels))):
            raise ValueError('Missing arm')
        if labels in (ARM_NAMES['Footprint'], NOISE, MEMORY, MOTION, ORDER, VECTORS) and any(a[:2] != arms[0][:2] for a in arms.values()):
            raise ValueError('Different input fixes in paired comparison')
        if 'neutral' in labels and arms[0] != arms[labels.index('neutral')]:
            raise ValueError('Neutral turn likelihood changed the GPS forecast')
        receiver = 'badge' if badge else 'phone'
        if near and not badge:
            station_times.add(utc)
        absent = [labels[i] for i, (_, _, outcome) in arms.items() if outcome is None]
        if absent:
            misses[receiver, 'any'] += 1
            misses.update((receiver, arm) for arm in absent)
            continue
        scope = 'partial' if any(r[2][0] for r in arms.values()) else 'complete'
        age = arms[0][0]
        band = '<300s' if age < 300000 else '300-599s' if age < 600000 else '600s+'
        if labels in (NOISE, MEMORY, MOTION, ORDER, VECTORS) and age < 300000:
            band = '<10s' if age < 10000 else '10-59s' if age < 60000 else '60-299s'
        phase = 'approach' if offset < 0 else 'first-minute' if offset < 60000 else 'later'
        for group in ('all', 'station' if near else 'away', band, f'leg-{leg}'):
            groups[receiver, scope, group].append(((leg, call), arms))
        if labels == ARMS:
            groups[receiver, scope, phase].append(((leg, call), arms))
    print('Trials:', dict(counts), 'Missing:', dict(misses))
    if replies is not None:
        counts = overlap(replies, station_times)
        print('Phone station times:', len(station_times), 'Recorded reply in the preceding 600s:',
              *(f'{name}={counts[name]}' for name in ('position', 'other', 'outside')))
    if scenario:
        print('Replays of the same observations:', scenario+1)
    if turns:
        print('Motion source:', design)
        for i, label in enumerate(labels):
            print(label, 'turns', {k: v for (arm, k), v in turns.items() if arm == i})
    if costs:
        for i, label in enumerate(labels):
            extra = 'checks' if labels[0] in ('previous', 'point') or comparison in ARM_NAMES['Policy'] else 'held'
            print(label, f'requests={costs[i, "requests"]}', f'positions={costs[i, "positions"]}',
                  f'{extra}={costs[i, "held"]}')
    for (receiver, scope, group), rows in sorted(groups.items()):
        print(receiver, scope, group, 'targets', len(rows), 'calls' if labels == ARMS else 'legs',
              len(set(k for k, _ in rows)))
        for i, name in enumerate(labels):
            values = [arms[i] for _, arms in rows]
            scores = [value[2][1] for value in values]
            ranks = [value[2][2] for value in values]
            coverage = [100*fmean(r <= p for r in ranks) for p in (.50, .80, .90, .95)]
            print(f'  {name:8} {fmean(scores):8.2f}', *(f'{p:5.1f}' for p in coverage))


def scenarios(files):
    for i, stream in enumerate(files):
        if i:
            yield 'Scenario'
        yield from stream


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    cmd = parser.add_subparsers(required=True)
    make = cmd.add_parser('extract')
    make.add_argument('phone', type=Path)
    make.add_argument('--leg', nargs=3, action='append', required=True, metavar=('START', 'END', 'TRAIN'))
    make.add_argument('--choices', type=Path, help='Use @pin for a recorded selection within a leg')
    make.add_argument('--reference', type=Path, action='append', default=[])
    make.add_argument('--warmup', type=int, default=5, choices=range(15))
    mode = make.add_mutually_exclusive_group()
    mode.add_argument('--budget', type=int, default=0, choices=(60, 180, 300, 420, 540),
                      help='Run full legs, with this many seconds until the first search')
    mode.add_argument('--live', action='store_true', help='Use the projected arrival to include delayed calls')
    mode.add_argument('--gap-stride', type=int, help='Start controlled motion gaps every N seconds for --blackouts')
    design = make.add_mutually_exclusive_group()
    design.add_argument('--receiver-memory', action='store_true', help='Vary position and speed memory for badge fixes')
    design.add_argument('--gps-noise', choices=('phone', 'badge'),
                        help='Vary phone GPS noise at fixed --budget times, or use local --reference inputs only')
    design.add_argument('--gps-vectors', choices=('phone', 'badge'),
                        help='Use course conditional on speed from the same GPS measurements')
    design.add_argument('--joint', action='store_true', help='Compare rolling and turn evidence on the same gaps')
    design.add_argument('--motion', action='store_true',
                        help='Compare GPS alone, turns during searches, all turns and reversed turns with fixed --budget')
    design.add_argument('--course-proxy', action='store_true', help='Use separate GPS courses as proxy turn measurements')
    make.add_argument('--handling', type=Path, help='Add measured phone motion from a stationary trial to proxy turns')
    make.add_argument('--gyro-seed', type=int, help='Add repeatable gyro bias and white noise to proxy turns')
    make.add_argument('--order-test', action='store_true', help='Compare immediate and batched turn delivery with controls')
    make.add_argument('--motion-quality', action='store_true',
                      help='Include Android speed and bearing uncertainty for --field-clocks')
    design.add_argument('--automatic', type=int, metavar='SECONDS',
                        help='Discover services from sparse fixes alone, with this offset to the first phone search')
    design.add_argument('--pinned-offset', type=int, metavar='SECONDS',
                        help='Use a rider choice and a common seed for --assist-plan or --assist-field')
    design.add_argument('--departure', action='store_true', help='Compare post-departure GPS windows with --budget')
    design.add_argument('--offsets', action='store_true', help='Export station axes and receiver samples for station_offsets.py')
    design.add_argument('--platforms', action='store_true', help='Vary the mapped platform footprint with --budget')
    design.add_argument('--policy', action='store_true', help='Compare the old and value-based rules with --budget')
    design.add_argument('--dwell', action='store_true', help='Compare station waits with fixed --budget times')
    make.set_defaults(run=extract)
    pair = cmd.add_parser('compare', help='Compare two builds with the same full-leg request rule')
    pair.add_argument('--pair', nargs=2, metavar=('BEFORE', 'AFTER'), action='append',
                      required=True, type=argparse.FileType('r'))
    pair.add_argument('--arm', choices=ARM_NAMES['Policy'] + ARM_NAMES['Budget'], default='value')
    pair.set_defaults(run=lambda args: summarize(compare(args.pair, args.arm), comparison=args.arm))
    detail = cmd.add_parser('diagnose', help='Group one policy by fix age, stop and forecast phase')
    detail.add_argument('files', nargs='+', type=argparse.FileType('r'))
    detail.add_argument('--arm', default='value')
    detail.set_defaults(run=lambda args: diagnose(args.files, args.arm))
    report = cmd.add_parser('report')
    report.add_argument('files', nargs='+', type=argparse.FileType('r'))
    report.add_argument('--replies', type=Path, help='Compare station times to actual replies in a .ride file')
    report.set_defaults(run=lambda args: summarize(scenarios(args.files),
                        recorded_replies(slots(args.replies.read_bytes())) if args.replies else None))
    args = parser.parse_args()
    args.run(args)
