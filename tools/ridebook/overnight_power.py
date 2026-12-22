#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check a Sidecar overnight log. Compare whole-device current at measured boundaries."""
import argparse
import json
from pathlib import Path
from statistics import median

from phone_gnss import checkpoints

S = 1_000_000_000
PHONE, LINK = 'ABBA', 'BCDDCB'


def intervals(rows, lo, hi):
    """Use measurement time for coverage. A delayed sensor batch can span two phases."""
    end = lo
    covered = 0
    lags = []
    for r in rows:
        start = r['startNs']
        until = start+3*S
        a, b = max(start, end), min(until, hi)
        if a < b:
            covered += b-a
            end = b
            lags.append(max(0, r['readyNs']-until)/S)
    return dict(covered_s=round(covered/S, 3), coverage_pct=round(100*covered/(hi-lo), 2),
                median_lag_s=round(median(lags), 3) if lags else None, max_lag_s=max(lags, default=None))


def phase(mode, a, b, events, motion):
    lo, hi = a['bootNs'], b['bootNs']
    seconds = (hi-lo)/S
    if seconds <= 0 or a['index']+1 != b['index']:
        raise ValueError('Check the order of the battery boundaries')
    span = [r for r in events if lo <= r['bootNs'] < hi]
    issues = []
    screen = (b['screenMs']-a['screenMs'])/1000
    if screen or a['interactive'] or b['interactive'] or any(r.get('edge', '').endswith('SCREEN_ON') for r in span):
        issues.append('screen')
    if a['charging'] or b['charging'] or any(r.get('edge', '').endswith('POWER_CONNECTED') for r in span):
        issues.append('charging')
    if a['saver'] != b['saver'] or any(r.get('edge', '').endswith('POWER_SAVE_MODE_CHANGED') for r in span):
        issues.append('saver')
    if any(r['type'] in ('listeners', 'raw', 'fix', 'engineOn', 'burstStart', 'networkLocation') or
           (r['type'] == 'assistReply' and 'startNs' in r) for r in span):
        issues.append('location')
    if 'run' not in b and any(r['type'].startswith('assist') for r in span):
        issues.append('contact')
    x, y = a.get('chargeUah', 0), b.get('chargeUah', 0)
    used = (x-y)/1000 if x > y > 0 else None
    if used is None:
        issues.append('phone counter')
    awake = (b['uptimeMs']-a['uptimeMs'])/1000
    if not 0 <= awake <= seconds+0.1:
        issues.append('uptime')
    row = dict(mode=mode, seconds=round(seconds, 3), awake_s=awake, screen_off_s=round(seconds-screen, 3),
               mAh=used, mA=round(3600*used/seconds, 4) if used is not None and not issues else None,
               gaps=sum(r['type'] == 'rollingGap' for r in span), issues=issues, **intervals(motion, lo, hi))
    if 'lateMs' in b:
        row['alarm_late_s'] = b['lateMs']/1000
    if 'run' in b:
        delta = a['badgeMah']-b['badgeMah']
        dt = b['badgeSeconds']
        polls, replies, payload = b['polls'], b['replies'], b['withMotion']
        if b['run'] != a['run'] or delta != b['badgeUsedMah'] or not 0 <= payload <= replies <= polls:
            raise ValueError('Inconsistent badge boundary')
        if delta <= 0 or not 2400 <= dt <= 2520:
            issues.append('badge counter')
        if abs(seconds-dt) > 20:
            issues.append('late boundary')
        expected = {'B': 0, 'C': 20, 'D': 40}[mode]
        if payload != expected or polls != expected:
            issues.append('missing delivery')
        row.update(badge_mAh=delta, badge_s=dt, badge_mA=round(3600*delta/dt, 4) if delta > 0 and dt > 0 else None,
                   polls=polls, replies=replies, with_motion=payload,
                   blocks_acknowledged=sum(r['blocks'] for r in span if r['type'] == 'assistRollingAck'))
    return row


def comparison(phases, index, field):
    # Match the first and last controls to opposite halves of the run.
    values = [p.get(field) for p in phases]
    a, b, c, d = values[0], values[index], values[-index-1], values[-1]
    if None in (a, b, c, d):
        return None
    return dict(first_mA=round(b-a, 3), last_mA=round(c-d, 3), change_mA=round((b-a+c-d)/2, 3))


def report(stream):
    marks, motion, events = [], [], []
    plan = end = stop = None
    truncated = False
    for r in checkpoints(stream):
        if r is None:
            truncated = True
            break
        kind = r.get('type')
        if kind == 'start':
            if plan is not None or r.get('powerPlan') not in (PHONE, LINK):
                raise ValueError('Supply one overnight battery test')
            plan = r['powerPlan']
        elif kind == 'nightBoundary':
            if not plan or r['index'] != len(marks) or len(marks) > len(plan) or ('run' in r) != (plan == LINK):
                raise ValueError('Missing or duplicate battery boundary')
            marks.append(r)
        elif kind == 'nightEnd':
            end = r
        elif kind == 'stop':
            stop = r
        elif kind == 'rolling':
            motion.append(r)
        else:
            events.append(r)
    if not plan:
        raise ValueError('Missing overnight header')
    complete = bool(len(marks) == len(plan)+1 and end and end['reason'] == 'Complete' and stop and not truncated)
    phases = [phase(mode, a, b, events, motion) for mode, a, b in zip(plan, marks, marks[1:])]
    sensor = next((r for r in events if r['type'] == 'rollingStart'), {})
    final = next((r for r in events if r['type'] == 'rollingEnd'), {})
    result = dict(plan=plan, complete=complete, reason=end['reason'] if end else 'Interrupted',
                  phases=phases, missing=len(plan)-len(phases), comparisons={},
                  sensor=dict(listening=sensor.get('listening'), fifo=sensor.get('fifo'),
                              wake_up=sensor.get('wakeUp'), samples=final.get('samples'),
                              flushed=final.get('flushed'), blocks=len(motion), gaps=final.get('gaps')))
    if not complete:
        return result
    issues = sorted({problem for p in phases for problem in p['issues']})
    result['issues'] = issues
    clean = not set(issues).difference({'phone counter', 'badge counter', 'missing delivery'})
    comparisons = result['comparisons']
    for index in range(1, len(plan)//2):
        label = plan[index]+'-'+plan[0]
        comparisons[label] = dict(phone=comparison(phases, index, 'mA') if clean else None)
        if plan == LINK:
            comparisons[label]['badge'] = comparison(phases, index, 'badge_mA') if clean else None
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('recording', type=Path)
    with parser.parse_args().recording.open('rb') as stream:
        print(json.dumps(report(stream), indent=2, allow_nan=False))
