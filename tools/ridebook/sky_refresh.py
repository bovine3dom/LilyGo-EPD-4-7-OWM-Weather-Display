#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the two-bearing GPS forecast against held-out IGS positions or a private receiver log."""
import argparse
from collections import Counter, defaultdict
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import numpy as np
from orbit_history import AGES, DATES, start
from orbit_trial import SITES, clearance, final_positions, forecast, separation, sight, yuma


def angles(v):
    return np.stack((np.degrees(np.arctan2(v[..., 0], v[..., 1])) % 360,
                     np.degrees(np.arcsin(np.clip(v[..., 2], -1, 1)))), axis=-1)


def unit(pair):
    a, e = np.radians(pair.T)
    return np.stack((np.sin(a)*np.cos(e), np.cos(a)*np.cos(e), np.sin(e)), axis=-1)


def execute(probe, lines, expected):
    raw = subprocess.check_output([probe], input=''.join(lines).encode('ascii'))
    values = np.fromstring(raw.decode('ascii'), sep=' ')
    if values.size != 2 * expected:
        raise ValueError('incomplete forecast reply')
    return values.reshape(expected, 2)


def describe(error):
    usable = error[np.isfinite(error)]
    row = dict(opportunities=len(error), predictions=len(usable))
    if len(usable):
        median, p95 = np.percentile(usable, [50, 95])
        row.update(median_deg=round(float(median), 3), p95_deg=round(float(p95), 3),
                   within_5_deg_pct=round(float(np.mean(usable <= 5)*100), 2))
    return row


def evaluate(probe, folder, profiles, lat_error=0, seed_age=None):
    # Each window starts with an empty state and two earlier integer-degree sky reports.
    manifest = json.loads((folder/'orbits.json').read_bytes())
    errors = defaultdict(list)
    counts = Counter()
    leads = (1, 2, 4, 8)
    for day in DATES:
        name, = {c['truth'] for c in manifest['cases'] if c['day'] == day.isoformat()}
        raw = (folder/name).read_bytes()
        if sha256(raw).hexdigest() != manifest['files'][name]['sha256']:
            raise ValueError('SP3 digest')
        xyz = final_positions(raw, day)
        source = xyz
        if seed_age is not None:
            c, = [c for c in manifest['cases'] if c['day'] == day.isoformat() and c['age'] == seed_age]
            raw = (folder/c['seed']).read_bytes()
            if sha256(raw).hexdigest() != manifest['files'][c['seed']]['sha256'] or c['toa'] > start(day)-seed_age*86400:
                raise ValueError('check seed date and digest')
            source = forecast(yuma(raw, c['toa']), c['toa'], start(day)+900*np.arange(96))
        for place, site in SITES.items():
            lines = []
            lon, lat, _ = site
            true = sight(xyz, site)
            observed = np.rint(angles(sight(source, site)))
            high = true[..., 2] >= np.sin(np.radians(10))
            visible = high & (clearance(true, profiles[place]) > 5) & (observed[..., 1] > 0)
            when, sv = np.nonzero(high[1:-max(leads)])
            for i, j in zip(when, sv):
                k = i+1
                lines.append('R\n')
                for t in (i, k):
                    if visible[t, j]:
                        a, e = observed[t, j]
                        lines.append(f'+ {j+1} {t*900} {lon} {lat+lat_error} {int(a)} {int(e)} 192\n')
                for dt in leads:
                    lines.append(f'? {j+1} {(k+dt)*900} {lon} {lat+lat_error}\n')
            pred = execute(probe, lines, len(when)*len(leads)).reshape(len(when), len(leads), 2)
            for m, dt in enumerate(leads):
                k = when+1+dt
                eligible = high[k, sv] & visible[when, sv] & visible[when+1, sv]
                # Include newly risen satellites in the separate coverage denominator.
                counts[dt] += int(high[1+dt:len(high)-max(leads)+dt].sum())
                errors[dt].append(separation(true[k, sv], unit(pred[:, m]))[eligible])
    return [dict(lead_min=15*dt, reference_high=counts[dt], **describe(np.concatenate(errors[dt]))) for dt in leads]


def replay(probe, blob, site):
    """Predict before revealing each real NAV-GPSINFO bearing. The receiver supplies both sides here."""
    from acquisition import channels, packets, segments
    lon, lat = site[:2]
    lines, refs = [], []
    for segment in segments(blob):
        prev = None
        for epoch in packets(segment)[0]:
            if 'gps' not in epoch.parts:
                continue
            if (not prev or prev.window != epoch.window or epoch.t-prev.t > 2100
                    or abs(((epoch.tick-prev.tick) % 2**32)/1000 - (epoch.t-prev.t)) > 5):
                lines.append('R\n')
            prev = epoch
            for sv, s in channels(epoch.parts['gps']).items():
                az, el, flags = s['azimuth_deg'], s['elevation_deg'], s['prediction_flags']
                if not (1 <= sv <= 32 and 0 <= az <= 360 and 0 < el <= 90 and flags & 0xd0 in (0x40, 0xc0)):
                    continue
                args = f'{sv} {round(epoch.t)} {lon} {lat}'
                lines.extend((f'? {args}\n', f'+ {args} {az} {el} {flags}\n'))
                refs.append((az, el))
    predictions = execute(probe, lines, len(refs))
    return describe(separation(unit(predictions), unit(np.asarray(refs).reshape(-1, 2))))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('probe', type=Path)
    mode = p.add_mutually_exclusive_group(required=True)
    mode.add_argument('--orbits', type=Path)
    mode.add_argument('--ride', type=Path)
    p.add_argument('--profiles', type=Path)
    p.add_argument('--lat-error', type=float, default=0)
    p.add_argument('--seed-age', type=int, choices=AGES, help='simulate receiver bearings calculated from an old almanac')
    p.add_argument('--site', choices=sorted(SITES), help='approximate receiver location during the recording')
    a = p.parse_args()
    if a.ride:
        if not a.site:p.error('supply --site for a ride')
        from acquisition import load
        result = replay(a.probe, load(a.ride), SITES[a.site])
    else:
        if not a.profiles:p.error('supply --profiles for the orbit trial')
        profiles = {k:np.asarray(v, dtype=float) for k,v in json.loads(a.profiles.read_bytes()).items()}
        if any(v.shape != (72,) or not np.all((0 <= v) & (v <= 90)) for v in profiles.values()):
            p.error('supply complete sky profiles')
        result = evaluate(a.probe, a.orbits, profiles, a.lat_error, a.seed_age)
    print(json.dumps(result, indent=2, allow_nan=False))
