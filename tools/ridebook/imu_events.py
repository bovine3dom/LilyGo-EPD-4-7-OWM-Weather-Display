#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Replay phone acceleration alone. Use continuous GPS to check rolling, stops and departures."""
import argparse
from bisect import bisect_left
from collections import Counter, deque
from dataclasses import dataclass, replace
import json
from math import dist, hypot, isfinite, log, sqrt
from pathlib import Path
from statistics import median

from imu_check import contrast, speed_bracket
from phone_gnss import replay_rows
from phone_link import AssistLog
from phone_sensor_check import Reference
from utc_windows import instant

S = 1_000_000_000
STEP = 3*S
BIN = S//4


@dataclass(frozen=True)
class Block:
    start: int
    ready: int
    vibration: float
    bounce: float
    swing: float


def measure(start, ready, samples):
    """Use fixed time bins even when the sensor changes rate. Keep a raw vibration control."""
    bins = [[] for _ in range(STEP//BIN)]
    for t, v in samples:
        bins[(t-start)//BIN].append(v)
    if not all(bins):
        return None
    mean = [tuple(sum(axis)/len(b) for axis in zip(*b)) for b in bins]
    norm = [sum(hypot(*v) for v in b)/len(b) for b in bins]
    bounce = median(abs(y-x) for x, y in zip(norm, norm[1:]))
    swing = median(dist(x, y) for x, y in zip(mean, mean[1:]))
    power = sum(dist(x, y)**2 for (_, x), (_, y) in zip(samples, samples[1:]))
    return Block(start, ready, sqrt(.5*power/(len(samples)-1)), bounce, swing)


def blocks(samples, period=0):
    """Finish on the first callback across each boundary. Split at breaks in the recording."""
    start = previous = None
    ready = 0
    part = []
    for t, receipt, v in samples:
        if previous is not None and t < previous:
            raise ValueError('Supply one ordered accelerometer recording')
        if previous is None or t-previous > S//10:
            part = []
            start = t
        previous = t
        ready = max(ready, t, receipt)
        if t >= start+STEP:
            if row := measure(start, ready, part):
                yield row
            start += STEP
            part = []
        if period and part and (t-start)//period == (part[-1][0]-start)//period:
            continue
        part.append((t, v))


def reference_runs(gps, lo, hi):
    """Split at gaps in the independent GPS. A missing fix leaves the IMU replay intact."""
    rows = []
    for t in gps.times:
        f = gps.gps[t]
        v = f.get('speedMps')
        if (not lo <= f['utcMs'] < hi or f.get('shared') or v is None or not isfinite(v) or v < 0):
            continue
        if rows and t-rows[-1][0] > 3*S:
            yield rows
            rows = []
        rows.append((t, v))
    if rows:
        yield rows


def transitions(run):
    """Date the 1 m/s crossing. Confirm both states with sustained speeds in the GPS labels."""
    state = band = last = None
    for i, (t, speed) in enumerate(run):
        new = 'depart' if speed >= 5 else 'stop' if speed < 1 else None
        if new != band:
            band, first = new, i
        if not band or t-run[first][0] < (8 if band == 'depart' else 12)*S:
            continue
        if state and state != band and run[first][0]-last < 90*S:
            j = first
            if band == 'depart':
                while j and run[j-1][1] >= 1:
                    j -= 1
            yield band, run[j][0]
        state, last = band, t


def match(runs, alarms):
    """Match one alert to one event. Leave alerts near gaps and window edges separate."""
    events = [event for run in runs for event in transitions(run)]
    matches, extra = {}, Counter()
    for direction, t in alarms:
        options = [(abs(t-at), i) for i, (kind, at) in enumerate(events)
                   if kind == direction and i not in matches and -15*S <= t-at <= 45*S]
        if options:
            matches[min(options)[1]] = t
        else:
            known = any(r[0][0] <= t-45*S and r[-1][0] >= t+15*S for r in runs)
            extra[direction, 'unmatched' if known else 'uncertain'] += 1
    return [(kind, t, (matches[i]-t)/S if i in matches else None) for i, (kind, t) in enumerate(events)], extra


def discharge(beats):
    """Whole-phone charge use between adjacent screen-off, discharging heartbeats."""
    duration = used = 0
    for a, b in zip(beats, beats[1:]):
        dt = b['bootNs']-a['bootNs']
        if 0 < dt <= 13*S and all(f.get('interactive') is False and f.get('charging') is False
                                   and (f.get('chargeUah') or 0) > 0 for f in (a, b)):
            duration += dt
            used += a['chargeUah']-b['chargeUah']
    return dict(seconds=round(duration/S, 3), mAh=used/1000, mA=round(3600*S*used/(1000*duration), 2) if duration else None)


def signals(row):
    """Return signed evidence around a crossover. Reduce the weight during handling."""
    def evidence(x, centre):
        return max(-1., min(1., log(max(x, .00001)/centre)))
    trust = 1/(1+(row.swing/.6)**2)
    return dict(raw=evidence(row.vibration, .037), bounce=evidence(row.bounce, .032),
                adjusted=trust*evidence(row.bounce/(.1+row.swing), .15))


def alerts(rows, name, length=7, threshold=.2):
    """Score trailing data only. The first state initializes the detector."""
    recent = deque(maxlen=length)
    state = last = None
    for row in rows:
        if row.start != last:
            state = None
            recent.clear()
        last = row.start+STEP
        recent.append(signals(row)[name])
        if len(recent) < length:
            continue
        level = sum(recent)/length
        event = 'depart' if level > threshold else 'stop' if level < -threshold else None
        if event and event != state:
            if state:
                yield event, row.ready
            state = event


def evaluate(fixes, motion, windows, length=7, threshold=.2, contacts=()):
    """Contacts are optional, sorted request times. They only affect delivery diagnostics."""
    gps = Reference(fixes, [])
    if not gps.times or not motion:
        raise ValueError('Supply continuous GPS and accelerometer data')
    origin = gps.gps[gps.times[0]]['utcMs']*1_000_000-gps.times[0]
    result, pairs, counts = {}, [], Counter()
    groups = []
    for leg, (lo, hi) in enumerate(windows):
        part = [r for r in motion if lo*1_000_000 <= origin+r.start and origin+r.start+STEP < hi*1_000_000]
        runs = list(reference_runs(gps, lo, hi))
        groups.append((part, runs))
        for row in part:
            info = speed_bracket(gps, row.start, row.start+STEP, lo, hi)
            if isinstance(info, str):
                counts[info] += 1
                continue
            state, _ = info
            counts[state] += 1
            if state != 'slow':
                pairs.append((leg, state, row))
    if not pairs:
        raise ValueError('No paired GPS and motion blocks in the specified windows')
    for name in signals(motion[0]):
        events, extra = [], Counter()
        for leg, (part, runs) in enumerate(groups):
            hits, unused = match(runs, alerts(part, name, length, threshold))
            extra.update(unused)
            for kind, t, lag in hits:
                event = dict(leg=leg, event=kind, utc_ms=(origin+t)//1_000_000,
                             lag_s=round(lag, 2) if lag is not None else None)
                if lag is not None:
                    # Earliest recorded request with a reply after detection.
                    # Measure from the GPS transition, including detector delay.
                    i = bisect_left(contacts, t+round(lag*S))
                    if i < len(contacts) and origin+contacts[i] < windows[leg][1]*1_000_000:
                        event['request_lag_s'] = round((contacts[i]-t)/S, 2)
                events.append(event)
        stats, auc = {}, {}
        for kind in ('stop', 'depart'):
            lags = [e['lag_s'] for e in events if e['event'] == kind]
            found = [x for x in lags if x is not None]
            stats[kind] = dict(total=len(lags), matched=len(found), unmatched=extra[kind, 'unmatched'],
                               uncertain=extra[kind, 'uncertain'], median_s=round(median(found), 3) if found else None)
        for k in ['all', *range(len(groups))]:
            scores = {'moving': [], 'stopped': []}
            for i, state, r in pairs:
                if k == 'all' or i == k:
                    value = r.vibration if name == 'raw' else r.bounce if name == 'bounce' else signals(r)[name]
                    scores[state].append(value)
            auc[str(k)] = contrast(scores['moving'], scores['stopped'])
        result[name] = dict(contrast=auc, events=events, **stats)
    return dict(counts=dict(counts), blocks=len(motion), trials=result)


def screen_off(edges, motion, searches):
    """Use complete lock periods. Any intervening plug event breaks a pair."""
    for a, b in zip(edges, edges[1:]):
        if a['edge'] != 'android.intent.action.SCREEN_OFF' or b['edge'] != 'android.intent.action.SCREEN_ON':
            continue
        start, end = a['bootNs'], b['bootNs']
        if end <= start or a['interactive'] or not b['interactive']:
            continue
        span = end-start
        def overlap(lo, hi):
            return max(0, min(hi, end)-max(lo, start))
        covered = sum(overlap(m.start, m.start+STEP) for m in motion)
        gps = sum(overlap(lo, hi) for lo, hi in searches)
        period = dict(seconds=round(span/S, 3), awake_s=(b['uptimeMs']-a['uptimeMs'])/1000,
                      covered_s=round(covered/S, 3), assist_gps_s=round(gps/S, 3), mAh=None, mA=None)
        if all(r.get('charging') is False and (r.get('chargeUah') or 0) > 0 for r in (a, b)):
            used = a['chargeUah']-b['chargeUah']
            if used >= 0:
                period.update(mAh=used/1000, mA=round(3600*S*used/(1000*span), 2))
        yield period


def monitor_report(info, rows, end, motion):
    """Verify live changes, including initialization and the reset after a sensor gap."""
    observed = [('depart' if r['change'] == 1 else 'stop', r['readyNs']) for r in rows if 'change' in r]
    expected = list(alerts(motion, 'adjusted', info['blocks'], info['threshold']))
    delays = [(m.ready-m.start-STEP)/S for m in motion]
    samples = sum(r['samples'] for r in rows)
    result = dict(sensor=info, closed=bool(end), blocks=len(rows), covered_s=len(rows)*STEP/S,
                  samples_per_s=round(samples*S/(len(rows)*STEP), 2) if rows else None,
                  median_lag_s=round(median(delays), 3) if rows else None,
                  max_lag_s=round(max(delays), 3) if rows else None,
                  score_errors=sum(abs(signals(m)['adjusted']-r['score']) > 1e-8 for m, r in zip(motion, rows)),
                  changes_match=observed == expected, rolling=sum(k == 'depart' for k, _ in observed),
                  quiet=sum(k == 'stop' for k, _ in observed))
    if end:
        duration = end['untilNs']-info['sinceNs']
        result.update(summary=end, counts_match=end['blocks'] == len(rows) and
                      end['samples'] == samples+end['partialSamples'], uncovered_s=round((duration-len(rows)*STEP)/S, 3))
    return result


def inspect(path, windows=(), period=0, length=7, threshold=None, batch=0):
    link, fixes, beats, requests = AssistLog(), {}, [], {}
    edges, summaries, searches = [], [], []
    start, sensor, end = {}, {}, {}

    def samples():
        with path.open('rb') as f:
            for r in replay_rows(f):
                kind = r['type']
                if kind == 'start':
                    start.update(r)
                    if windows and r.get('requestsOnly'):
                        raise ValueError('Use a continuous GPS recording for reference windows')
                if kind == 'start' or kind.startswith('assist'):
                    link.observe(r)
                    if kind == 'assistRequest':
                        requests[r['id']] = r['bootNs']
                    elif kind == 'assistReply' and 'startNs' in r:
                        searches.append((r['startNs'], r['endNs']))
                elif kind == 'power':
                    edges.append(r)
                elif kind == 'rollingStart':
                    sensor.update(r)
                elif kind == 'rolling':
                    summaries.append(r)
                elif kind == 'rollingEnd':
                    end.update(r)
                elif windows and kind == 'motion' and r['sensor'] == 'accel':
                    vector = tuple(r.get(k) for k in ('x', 'y', 'z'))
                    if all(x is not None and isfinite(x) for x in vector):
                        yield r['elapsedNs'], r['bootNs'], vector
                elif kind == 'fix' and not r.get('mock'):
                    fixes[r['elapsedNs']] = r
                elif kind == 'beat':
                    beats.append(r)
    motion = list(blocks(samples(), period))
    result = dict(requests_only=link.requests_only, train_motion=start.get('trainMotion', False),
                  raw_motion=start.get('motionTrial', False), requests=len(requests), gps_replies=len(searches))
    if sensor:
        if period or batch:
            raise ValueError('Use raw acceleration for sample or delivery simulation')
        motion = [Block(r['startNs'], r['readyNs'], r['vibration'], r['bounce'], r['swing']) for r in summaries]
        result['monitor'] = monitor_report(sensor, summaries, end, motion)
    elif batch and motion:
        # Group callback receipts on a fixed grid. Never move a callback earlier.
        t = motion[0].start
        motion = [replace(b, ready=t+((b.ready-t+batch-1)//batch)*batch) for b in motion]
    result['screen_off'] = list(screen_off(edges, motion, searches))
    if not windows:
        return result
    if threshold is None:
        threshold = sensor.get('threshold', .2)
    for f in fixes.values():
        if link.shared(f):
            f['shared'] = True
    contacts = sorted(t for key, t in requests.items() if key in link.replies)
    result.update(evaluate(fixes.values(), motion, windows, length, threshold, contacts))
    result['screen_off_phone'] = discharge(beats)
    return result


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('phone', type=Path)
    p.add_argument('--window', type=instant, nargs=2, action='append', default=[], metavar=('FROM', 'UNTIL'),
                   help='also score alerts against continuous GPS in this train interval')
    p.add_argument('--period-ms', type=int, choices=(0, 20, 40, 80), default=0, help='keep the first sample in each time bin')
    p.add_argument('--batch-s', type=int, default=0, help='simulate fixed delivery intervals for raw samples')
    p.add_argument('--blocks', type=int, default=7, help='number of trailing three-second blocks')
    p.add_argument('--threshold', type=float, help='alert level (default: recorded setting, .2 for raw)')
    args = p.parse_args()
    windows = args.window
    if any(a >= b for a, b in windows) or any(b > c for (_, b), (c, _) in zip(windows, windows[1:])):
        p.error('Use ordered, disjoint train windows')
    if args.blocks < 1 or (args.threshold is not None and not 0 < args.threshold < 1):
        p.error('Use a positive block count and a threshold between zero and one')
    if args.batch_s < 0 or (not windows and (args.period_ms or args.batch_s)):
        p.error('Use reference windows and a positive interval for simulation')
    print(json.dumps(inspect(args.phone, windows, args.period_ms*1_000_000, args.blocks, args.threshold, args.batch_s*S),
                     indent=2, allow_nan=False))
