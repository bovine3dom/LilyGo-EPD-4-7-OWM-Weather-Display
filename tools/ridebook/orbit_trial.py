#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Blind GPS direction forecast. Propagate historical Yuma elements and score against IGS final SP3 positions."""
import argparse
from collections import defaultdict
from datetime import date
import gzip
from hashlib import sha256
import json
from math import cos, radians, sin, sqrt
from pathlib import Path
import numpy as np

from orbit_history import AGES, DATES, WEEK, start

MU = 3.986005e14
SPIN = 7.2921151467e-5
# Public station locations. The evaluation uses a complete GPS day at each station.
SITES = {'Luzern': (8.3102, 47.0502, 440), 'Engelberg': (8.4025, 46.8195, 1000),
         'Grafenort': (8.3724, 46.8706, 570), 'Glenfinnan': (-5.4497, 56.8724, 100)}


def yuma(data, toa):
    found = {}
    for block in data.decode('ascii').split('******** Week ')[1:]:
        rows = [line.split(':', 1) for line in block.splitlines() if ':' in line]
        if [k.strip() for k, _ in rows] != ['ID', 'Health', 'Eccentricity', 'Time of Applicability(s)',
                'Orbital Inclination(rad)', 'Rate of Right Ascen(r/s)', 'SQRT(A)  (m 1/2)',
                'Right Ascen at Week(rad)', 'Argument of Perigee(rad)', 'Mean Anom(rad)',
                'Af0(s)', 'Af1(s/s)', 'week']:
            raise ValueError('Yuma format')
        sv, health, ecc, t, inc, rate, root, node, arg, anomaly, _, _, week = (float(v) for _, v in rows)
        if (sv != int(sv) or not 1 <= sv <= 32 or sv in found or t != toa % WEEK
                or week != (toa // WEEK) % 1024):
            raise ValueError('Yuma satellite or time')
        if health == 0:
            if not (0 <= ecc < .1 and 5000 < root < 5300 and .7 < inc < 1.2 and abs(rate) < 1e-6
                    and all(abs(x) <= 3.142 for x in (node, arg, anomaly))):
                raise ValueError('Yuma elements')
            found[int(sv)] = (ecc, inc, rate, root, node, arg, anomaly)
    if not found:
        raise ValueError('empty Yuma almanac')
    return found


def forecast(elements, toa, when):
    """GPS seconds in, ECEF metres out. Keep the whole interval across GPS week boundaries."""
    elapsed = np.asarray(when, dtype=np.float64) - toa
    points = np.full((len(elapsed), 32, 3), np.nan)
    for sv, (ecc, inc, rate, root, node, arg, anomaly) in elements.items():
        mean = (anomaly + sqrt(MU) / root**3 * elapsed) % (2 * np.pi)
        E = mean.copy()
        for _ in range(5):
            E -= (E - ecc*np.sin(E) - mean) / (1 - ecc*np.cos(E))
        x = root**2 * (np.cos(E) - ecc)
        y = root**2 * sqrt(1 - ecc**2) * np.sin(E)
        u, v = x*cos(arg) - y*sin(arg), x*sin(arg) + y*cos(arg)
        omega = node + (rate - SPIN) * elapsed - SPIN * (toa % WEEK)
        points[:, sv-1] = np.stack((u*np.cos(omega) - v*cos(inc)*np.sin(omega),
                                      u*np.sin(omega) + v*cos(inc)*np.cos(omega), v*sin(inc)), axis=-1)
    return points


def final_positions(raw, day):
    lines = gzip.decompress(raw).decode('ascii').splitlines()
    if not (lines[0].startswith(('#cP', '#dP')) and lines[12].split()[3] == 'GPS'):
        raise ValueError('expected IGS GPS time')
    result = np.full((96, 32, 3), np.nan)
    k = -1
    for line in lines:
        if line.startswith('* '):
            k += 1
            year, month, d, h, m, sec = line[1:].split()
            if date(int(year), int(month), int(d)) != day or int(h)*3600 + int(m)*60 + float(sec) != k*900:
                raise ValueError('SP3 epoch')
        if line.startswith('PG'):
            sv = int(line[2:4])
            if not 1 <= sv <= 32 or not 0 <= k < 96 or np.isfinite(result[k, sv-1, 0]):
                raise ValueError('SP3 record')
            if line[79:80] == 'P':
                raise ValueError('predicted orbit in reference')
            xyz = np.array([float(line[i:i+14]) for i in (4, 18, 32)]) * 1000
            if np.all(xyz == 0):
                continue
            if not 2.4e7 < np.linalg.norm(xyz) < 2.9e7:
                raise ValueError('SP3 position')
            result[k, sv-1] = xyz
    if k != 95 or np.isfinite(result[:, :, 0]).sum(axis=1).min() < 24:
        raise ValueError('incomplete SP3 day')
    return result


def sight(xyz, site):
    lon, lat, h = site
    a, b = radians(lon), radians(lat)
    e2 = 6.6943799901413165e-3
    n = 6378137 / sqrt(1 - e2*sin(b)**2)
    location = [(n+h)*cos(b)*cos(a), (n+h)*cos(b)*sin(a), (n*(1-e2)+h)*sin(b)]
    local = np.array([[-sin(a), cos(a), 0], [-sin(b)*cos(a), -sin(b)*sin(a), cos(b)],
                      [cos(b)*cos(a), cos(b)*sin(a), sin(b)]])
    vectors = (xyz - location) @ local.T
    return vectors / np.linalg.norm(vectors, axis=-1, keepdims=True)


def separation(truth, predicted):
    return np.degrees(np.arccos(np.clip(np.sum(truth * predicted, axis=-1), -1, 1)))


def clearance(lines, skyline):
    east, north, up = np.moveaxis(lines, -1, 0)
    azi = np.nan_to_num(np.arctan2(east, north))
    cells = np.rint(np.degrees(azi)/5).astype(int) % 72
    return np.degrees(np.arcsin(np.clip(up, -1, 1))) - skyline[cells]


def trial(folder, profiles=None, export_final=None):
    manifest = json.loads((folder/'orbits.json').read_bytes())
    def get(name):
        if Path(name).name != name:
            raise ValueError('local input name')
        data = (folder/name).read_bytes()
        if sha256(data).hexdigest() != manifest['files'][name]['sha256']:
            raise ValueError('input digest')
        return data
    errors, shadow = defaultdict(list), defaultdict(list)
    observed, days = set(), {}
    for case in manifest['cases']:
        day = date.fromisoformat(case['day'])
        t, age, toa = start(day), case['age'], case['toa']
        if (day, age) in observed or not 0 <= t - age * 86400 - toa <= 172800:
            raise ValueError('duplicate or late forecast seed')
        observed.add((day, age))
        # Forecast solely from the old almanac, including its original health flags.
        prediction = forecast(yuma(get(case['seed']), toa), toa, t + 900*np.arange(96))
        if day not in days:
            days[day] = final_positions(get(case['truth']), day)
        for name, site in SITES.items():
            actual = sight(days[day], site)
            ahead = sight(prediction, site)
            high = actual[:, :, 2] >= sin(radians(10))
            errors[age].append(separation(actual, ahead)[high])
            if profiles is not None:
                a = clearance(actual, profiles[name])
                b = clearance(ahead, profiles[name])
                # Include PRNs below the horizon to penalize false predicted visibility.
                valid = np.isfinite(a) & np.isfinite(b) & (np.abs(a) > 5) & (np.abs(b) > 5)
                shadow[age].append((np.count_nonzero(valid & (a > 0) & (b < 0)),
                                    np.count_nonzero(valid & (a > 0)),
                                    np.count_nonzero(valid & (b > 0) & (a < 0)),
                                    np.count_nonzero(valid & (b > 0))))
    if observed != {(d, a) for d in DATES for a in AGES}:
        raise ValueError('incomplete trial')
    rows = []
    for age in AGES:
        e = np.concatenate(errors[age])
        usable = e[np.isfinite(e)]
        pct = lambda n, total: round(100*n/total, 2) if total else None
        row = dict(min_age_days=age, references=len(e), missing=len(e)-len(usable),
                   median_deg=round(float(np.median(usable)), 3), p95_deg=round(float(np.percentile(usable, 95)), 3),
                   within_5_deg_pct=pct(int((e <= 5).sum()), len(e)))
        if shadow[age]:
            lost, clear, extra, predicted = map(int, np.sum(shadow[age], axis=0))
            row.update(false_block_pct=pct(lost, clear), false_clear_pct=pct(extra, predicted))
        rows.append(row)
    if export_final is not None:
        # Fixed 32-slot GPS epochs, including unavailable PRNs as NaNs, for the firmware skyline replay.
        with export_final.open('xb') as f:
            for day in DATES:
                days[day].astype('<f4').tofile(f)
    return dict(days=len(days), sites=list(SITES), ages=rows)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('folder', type=Path)
    p.add_argument('--profiles', type=Path, help='local JSON object: site name to 72 terrain angles')
    p.add_argument('--export-final', type=Path, help='write ECEF metres to a new file for check_flash_skyline')
    args = p.parse_args()
    profiles = None
    if args.profiles:
        profiles = {k:np.asarray(v, dtype=float) for k,v in json.loads(args.profiles.read_bytes()).items()}
        if any(a.shape != (72,) or not np.all((0 <= a) & (a <= 90)) for a in profiles.values()):
            p.error('supply complete sky profiles')
    print(json.dumps(trial(args.folder, profiles, args.export_final), indent=2, allow_nan=False))
