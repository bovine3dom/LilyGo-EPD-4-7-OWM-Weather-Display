# SPDX-License-Identifier: GPL-3.0-only
"""Make blinded range trials from one continuous Sidecar recording."""
import base64
from bisect import bisect_left
from math import ceil, isfinite, log2
import struct
import subprocess

from check_phone_orbits import encoder
from decode_flight import slots
from phone_gnss import (CODE_LOCK, GPS, MSEC_AMBIGUOUS, TOW, WEEK_NS,
                        badge_sessions, badge_time_ms, checkpoints, project)
from phone_lnav import code_epoch, unpack
from utc_windows import instant


def trials(seeds, targets, phone_times, age=150):
    """Withhold one reference per trial in a 30 s interval after the burst."""
    if age < 135:
        raise ValueError('The reference must follow the raw window')
    times = sorted(targets)
    fixes = sorted(phone_times)
    used = set()
    for t in sorted(seeds):
        start = t + age * 1000
        i = bisect_left(times, start)
        if i < len(times) and times[i] < start + 30000 and times[i] not in used:
            u = times[i]
            used.add(u)
            j = bisect_left(fixes, t + 120000)
            quiet = j == len(fixes) or fixes[j] >= t + 135000
            yield (' '.join(map(str, (*seeds[t], u, *targets[u], int(quiet)))) + '\n').encode()


def forecast(r):
    """Zero-length signal frame followed by one archived forecast page."""
    data = base64.b64decode(r['forecastCasic'], validate=True)
    if not 1 <= r['records'] <= 32 or len(data) != 82 * r['records']:
        raise ValueError('Incomplete GPS forecast')
    return struct.pack('<IBIIB', r['bootNs'] // 1000000 & 0xffffffff, 0,
                       r['issuedUtc'], r['forecastUtc'], r['records']) + data


def latency(row, clock, utc=None):
    """Elapsed time to callback, rounded up to the next ms."""
    if 'elapsedNs' in clock and 'bootNs' in row:
        return max(0, (row['bootNs'] - clock['elapsedNs'] + 999999) // 1000000)
    return max(0, row['wallMs'] - (row['utcMs'] if utc is None else utc))


def locked_epoch(row):
    """Simulate the Assist callback using the elapsed clock and Android wall time."""
    clock = row['clock']
    now = row['bootNs']//1000000
    age = now-clock.get('elapsedNs', row['bootNs'])//1000000
    utc = row['wallMs']-(age if 0 <= age <= 5000 else 0)
    best = {}
    for m in row['signals']:
        sv, state = m['sv'], m['state']
        if (m['system'] != GPS or not 1 <= sv <= 32 or not state & CODE_LOCK or m.get('code') != 'C'
                or abs(m.get('hz', 0)-1575420000) > 1000000 or not 0 <= m['txNs'] < WEEK_NS
                or m['txSigmaNs'] < 0 or not isfinite(m['offsetNs'])):
            continue
        # Use the same time preference and quantised uncertainty as AssistPacket.Codes.
        rank = (2 if not state & TOW else int(bool(state & MSEC_AMBIGUOUS)),
                min(255, ceil(8*log2(1+m['txSigmaNs']))))
        if sv not in best or rank < best[sv][0]:
            best[sv] = rank, m
    return utc, [best[sv][1] for sv in sorted(best)]


def experiment(path, start, end, wire, rides, graph=False, quality=False):
    lo, hi = instant(start), instant(end)
    if lo >= hi:
        raise ValueError('The end time must follow the start time')
    seeds, targets, inputs, ticks = {}, {}, [], []
    seen, bins, phone_times = set(), set(), set()
    with path.open('rb') as f:
        for r in checkpoints(f):
            if not r:
                continue
            if r['type'] == 'fix' and not r.get('mock') and lo <= r['utcMs'] < hi:
                t, radius = r['utcMs'], r.get('accuracyM')
                phone_times.add(t)
                if radius is None or not isfinite(radius) or radius <= 0:
                    continue
                if not rides and (graph or radius <= 25):
                    targets[t] = (*project(r['lon'], r['lat']), radius / 1.5096)
                speed, angle = r.get('speedMps'), r.get('bearingDeg')
                if (t // 30000 not in bins and speed is not None and isfinite(speed)
                        and angle is not None and 0 <= angle <= 360
                        and (not graph or latency(r, r) <= 120000)):
                    bins.add(t // 30000)
                    seeds[t] = (t, round(r['lat']*1e5), round(r['lon']*1e5),
                                round(speed*100)*.036, radius, round(angle/2)*2)
                    if quality:
                        seeds[t] += (r.get('speedSigmaMps', -1), r.get('bearingSigmaDeg', -1))
            elif r['type'] == 'assistReply' and 'forecastCasic' in r and r['wallMs'] < hi:
                # A page received before boarding can still cover this ride.
                # Preserve receipt order, including callbacks in the same second.
                ticks.append(forecast(r))
            elif r['type'] == 'nav' and lo <= r['wallMs'] < hi and unpack(r):
                inputs.append('nav {sv} {subId} {status} {data}'.format(**r))
                ticks.extend([r['bootNs'] // 1000000] * 3)
            elif r['type'] == 'raw':
                if graph:
                    utc, rows = locked_epoch(r)
                else:
                    utc, _, rows = code_epoch(r)
                if utc is None or not lo <= utc < hi or len(rows) < 2 or utc in seen:
                    continue
                seen.add(utc)
                if graph:
                    # Private host framing. Keep the receiver timestamp in
                    # the original packets and add the callback latency.
                    lag = r['wallMs']-utc
                    ticks.append(struct.pack('<IB', min(0xffffffff, lag), 255))
                inputs.append(f'epoch {len(rows)} {utc}')
                for m in rows:
                    inputs.append('code {sv} {txNs} {offsetNs} {txSigmaNs} {cn0} {rateMps} {rateSigmaMps} {state}'.format(**m))
                ticks.extend([r['bootNs'] // 1000000] * (1 + len(rows)))
    if rides:
        for r in slots(badge_sessions(rides)):
            if not r or r.kind != 1 or r.flags & 64 or r.receiver_tod_ms >= 86400000:
                continue
            t = badge_time_ms(r)
            if lo <= t < hi and 0 < r.sigma_m < 255 and min(r.x_m, r.y_m) > -(1 << 31):
                targets[t] = (r.x_m, r.y_m, r.sigma_m)
    # Keep message order and the actual time between navigation subframes.
    raw = subprocess.run(encoder(wire.parent), input='\n'.join(inputs).encode(),
                         stdout=subprocess.PIPE, check=True).stdout
    pos = 0
    with wire.open('wb') as out:
        for tick in ticks:
            if isinstance(tick, bytes):
                out.write(tick)
                continue
            length = raw[pos] + 1
            out.write(struct.pack('<I', tick & 0xffffffff))
            out.write(raw[pos:pos+length])
            pos += length
    if pos != len(raw):
        raise ValueError('Unexpected packet count from Sidecar encoder')
    print('Reference:', 'badge' if rides else 'phone', flush=True)
    ages = (150, 300, 600) if graph else (150,)
    return b''.join(row for age in ages for row in trials(seeds, targets, phone_times, age))
