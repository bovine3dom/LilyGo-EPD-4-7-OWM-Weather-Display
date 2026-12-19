#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Recover GPS L1 broadcast orbits from a Rail Sidecar log for retrospective checks."""
import argparse
from base64 import b64decode
from collections import Counter, defaultdict
from dataclasses import dataclass
from datetime import datetime
import gzip
import json
from math import atan2, cos, dist, isfinite, pi, sin, sqrt
from pathlib import Path
from statistics import median
import struct
import zlib

from flight_report import stats
from phone_gnss import checkpoints, epoch_time, gps_l1, nearest, relative_l1, WEEK_NS
from utc_windows import excluded, parse_with_windows
from range_factor import C, OMEGA, geometric


def signed(v, n):
    return v - (1 << n) if v >> (n - 1) else v


def week_delta(t):
    return (t + 302400) % 604800 - 302400


def unpack(row):
    """Android LNAV: ten MSB-first 30-bit words in 32-bit slots. Use HAL parity status."""
    if row['messageType'] != 0x101 or row['status'] not in (1, 2) or not 1 <= row['sv'] <= 32:
        return None
    data = b64decode(row['data'], validate=True)
    if len(data) != 40:
        return None
    words = struct.unpack('>10I', data)
    # D30* from the preceding word controls inversion of the next 24 data bits.
    # Recover the first polarity from the TLM preamble. Ignore the two padding bits.
    inv = ((words[0] >> 22) & 255) == 0x74
    w = []
    for word in words:
        w.append(((word >> 6) & 0xffffff) ^ (0xffffff if inv else 0))
        inv = word & 1
    sub = (w[1] >> 2) & 7
    if w[0] >> 16 != 0x8b or sub != row['subId'] or sub not in (1, 2, 3) or w[1] & 64:
        return None
    if sub == 1 and (w[2] >> 2) & 63:  # SV health
        return None
    issue = w[{1: 7, 2: 2, 3: 9}[sub]] >> 16
    return sub, issue, w


@dataclass
class Orbit:
    week: int
    toc: int
    af0: float
    af1: float
    af2: float
    tgd: float
    crs: float
    dn: float
    m0: float
    cuc: float
    eccentricity: float
    cus: float
    root_a: float
    toe: int
    cic: float
    node: float
    cis: float
    tilt: float
    crc: float
    omega: float
    node_rate: float
    tilt_rate: float
    absolute_week: int | None = None  # RINEX provides a full week; LNAV has ten bits.

    @classmethod
    def from_words(cls, a, b, c):
        # IS-GPS-200N, figure 20-1 and tables 20-I to 20-III.
        def pair(w, i):
            return ((w[i] & 255) << 24) | w[i+1]

        def angle(w, i):
            return signed(pair(w, i), 32) * pi * 2**-31

        return cls(a[2] >> 14, (a[7] & 65535) * 16,
                   signed(a[9] >> 2, 22) * 2**-31, signed(a[8] & 65535, 16) * 2**-43,
                   signed(a[8] >> 16, 8) * 2**-55, signed(a[6] & 255, 8) * 2**-31,
                   signed(b[2] & 65535, 16) / 32, signed(b[3] >> 8, 16) * pi * 2**-43,
                   angle(b, 3), signed(b[5] >> 8, 16) * 2**-29, pair(b, 5) * 2**-33,
                   signed(b[7] >> 8, 16) * 2**-29, pair(b, 7) * 2**-19, (b[9] >> 8) * 16,
                   signed(c[2] >> 8, 16) * 2**-29, angle(c, 2),
                   signed(c[4] >> 8, 16) * 2**-29, angle(c, 4),
                   signed(c[6] >> 8, 16) / 32, angle(c, 6),
                   signed(c[8], 24) * pi * 2**-43, signed((c[9] >> 2) & 16383, 14) * pi * 2**-43)

    def valid(self, week, tow):
        # Use the central four-hour fit even if a satellite offers an extended fit.
        return (week % 1024 == self.week and self.absolute_week in (None, week)
                and 0 <= self.eccentricity <= .03
                and 5000 < self.root_a < 5300 and self.toc < 604800 and self.toe < 604800
                and max(abs(week_delta(tow-self.toe)), abs(week_delta(tow-self.toc))) <= 7200)

    def transmit(self, sv_time):
        """Transmit-frame ECEF in metres, and the L1 C/A satellite clock correction in metres."""
        # IS-GPS-200N §20.3.3.3.3 and table 20-IV. Convert SV time to GPS time.
        a = self.root_a**2
        e = self.eccentricity
        clock = 0
        for _ in range(2):
            t = sv_time - clock
            dt = week_delta(t - self.toc)
            tk = week_delta(t - self.toe)
            mean = self.m0 + (sqrt(3.986005e14 / a**3) + self.dn) * tk
            E = mean
            for _ in range(4):
                E += (mean - E + e*sin(E)) / (1 - e*cos(E))
            clock = (self.af0 + dt*(self.af1 + dt*self.af2) - self.tgd
                     - 4.442807633e-10 * e * self.root_a * sin(E))
        phi = atan2(sqrt(1-e*e)*sin(E), cos(E)-e) + self.omega
        s, c = sin(2*phi), cos(2*phi)
        u = phi + self.cus*s + self.cuc*c
        radius = a*(1-e*cos(E)) + self.crs*s + self.crc*c
        tilt = self.tilt + self.tilt_rate*tk + self.cis*s + self.cic*c
        node = self.node + (self.node_rate-OMEGA)*tk - OMEGA*self.toe
        x, y = radius*cos(u), radius*sin(u)
        xyz = (x*cos(node)-y*cos(tilt)*sin(node), x*sin(node)+y*cos(tilt)*cos(node), y*sin(tilt))
        return xyz, clock*C


class Broadcasts:
    """Collect GPS orbit messages in order of receipt, one recording per instance."""
    def __init__(self):
        self.parts = defaultdict(dict)
        self.orbits = defaultdict(list)

    def receive(self, row):
        decoded = unpack(row)
        if not decoded:
            return
        sub, issue, w = decoded
        bundle = self.parts[row['sv'], issue]
        bundle[sub] = row['bootNs'], w
        if len(bundle) < 3 or max(abs(t-row['bootNs']) for t, _ in bundle.values()) > 7200*10**9:
            return
        ephemeris = Orbit.from_words(*(bundle[i][1] for i in (1, 2, 3)))
        if ephemeris not in self.orbits[row['sv']]:
            self.orbits[row['sv']].append(ephemeris)


def orbits(path):
    # This is an offline replay. A later broadcast can describe an earlier measurement.
    nav = Broadcasts()
    with path.open('rb') as f:
        for row in checkpoints(f):
            if row and row['type'] == 'nav':
                nav.receive(row)
    return nav.orbits


def rinex_orbits(path):
    """Read GPS LNAV records from a local RINEX 3 navigation file (IGS table A6)."""
    def fields(line, start, count):
        values = [float(line[i:i+19].replace('D', 'E')) for i in range(start, start+count*19, 19)]
        if not all(map(isfinite, values)):
            raise ValueError('Non-finite RINEX field')
        return values

    nav = defaultdict(list)
    with (gzip.open if path.suffix == '.gz' else open)(path, 'rt', encoding='ascii') as f:
        header = f.readline()
        if not (header.lstrip().startswith('3.') and header[20:21] == 'N'
                and any('END OF HEADER' in line for line in f)):
            raise ValueError('Supply a RINEX 3 navigation file')
        for line in f:
            if not line.startswith('G'):
                continue
            sv = int(line[1:3])
            toc = datetime.strptime(line[4:23], '%Y %m %d %H %M %S')
            week, sec = divmod(int((toc-datetime(1980, 1, 6)).total_seconds()), 604800)
            clock = fields(line, 23, 3)
            block = [f.readline() for _ in range(7)]
            if not all(b.startswith('    ') for b in block):
                raise ValueError('Incomplete GPS navigation record')
            v = [x for b in block[:6] for x in fields(b, 4, 4)]
            if (not 1 <= sv <= 32 or v[21] != 0 or v[20] >= 8192 or v[18] != week
                    or v[0] != int(v[23]) % 256 or not 0 <= v[8] < 604800):
                continue
            nav[sv].append(Orbit(week % 1024, sec, *clock, v[22], *v[1:17], week))
    if not nav:
        raise ValueError('No healthy GPS orbits in navigation file')
    return nav


def code_epoch(row):
    """Use one common clock per epoch, even when only differences are available."""
    clock = row['clock']
    if not clock.get('fullBiasNs'):
        return relative_l1(row)
    utc, _ = epoch_time(clock, None, None)
    week = (clock['timeNs'] - clock['fullBiasNs']) // WEEK_NS
    return utc, week, [s for s in gps_l1(row) if s.get('code') == 'C']


def orbit_at(sv, week, tow, nav):
    """Select the closest valid orbit for code and rate observations."""
    return min((e for e in nav.get(sv, ()) if e.valid(week, tow)),
               key=lambda e: abs(week_delta(tow-e.toe)), default=None)


def observations_at(signals, week, nav):
    """Match one epoch against the supplied orbit snapshot, strongest signal first."""
    observations = []
    for m in signals:
        tow = m['txNs'] / 1e9
        eph = orbit_at(m['sv'], week, tow, nav)
        if eph is None:
            continue
        xyz, correction = eph.transmit(tow)
        # All consumers remove one common clock. A shared origin
        # for the measured ranges cancels with that clock.
        value = m['relative_m'] if 'relative_m' in m else m['pseudorange_m']
        observations.append((m['cn0'], m['sv'], value + correction, xyz))
    return sorted(observations, reverse=True)


def epochs(path, nav, *, differences_only=False):
    seen = set()
    with path.open('rb') as f:
        for row in checkpoints(f):
            if not row or row['type'] != 'raw' or not row['signals']:
                continue
            clock = row['clock']
            key = clock['discontinuities'], clock['timeNs']
            if key in seen or (differences_only and clock.get('fullBiasNs')):
                continue
            seen.add(key)
            utc, week, signals = code_epoch(row)
            if week is None:
                continue
            yield utc, observations_at(signals, week, nav)


def ecef(lon, lat, height):
    a, b = lon*pi/180, lat*pi/180
    e2 = .0066943799901413165
    n = 6378137 / sqrt(1 - e2*sin(b)**2)
    return ((n+height)*cos(b)*cos(a), (n+height)*cos(b)*sin(a), ((1-e2)*n+height)*sin(b))


def free_position(observations):
    """Diagnostic 3D solution for one epoch. Use at least one redundant range."""
    if len(observations) < 5:
        return None
    import numpy as np
    # Start at the geocentre. Subtracting the column means fits a common
    # clock at every iteration, for both absolute and differenced ranges.
    p = np.zeros(3)
    satellites = np.array([s[3] for s in observations])
    measured = np.array([s[2] for s in observations])
    for _ in range(12):
        delta = measured - [geometric(p, sv, 'transmit-ecef') for sv in satellites]
        jac = p - satellites
        jac /= np.linalg.norm(jac, axis=1)[:, None]
        step, _, rank, singular = np.linalg.lstsq(
            jac-jac.mean(axis=0), delta-delta.mean(), rcond=None)
        if rank < 3 or not np.isfinite(step).all():
            return None
        p += step
        if np.linalg.norm(step) < .001:
            if 6.3e6 < np.linalg.norm(p) < 6.5e6:
                return p, float(np.sqrt(np.sum(singular**-2)))
            return None
    return None


def pair_error(obs, ref):
    """Signed range difference error for the two strongest simultaneous signals."""
    a, b = [v-geometric(ref, xyz, 'transmit-ecef') for _, _, v, xyz in obs[:2]]
    return a-b


def pair_check(obs, ref):
    """Compare a pair with a nearby site. The track direction determines the useful gradient."""
    x, y, z = ref
    lon = atan2(y, x)
    lat = atan2(z, (1-.0066943799901413165)*sqrt(x*x+y*y))
    east = (-sin(lon), cos(lon), 0)
    north = (-sin(lat)*cos(lon), -sin(lat)*sin(lon), cos(lat))
    error = pair_error(obs, ref)
    def slope(axis):
        return pair_error(obs, tuple(p+d for p, d in zip(ref, axis)))-error
    return dict(pair_residual_m=round(abs(error), 2),
                max_horizontal_change_m_per_km=round(1000*sqrt(slope(east)**2+slope(north)**2), 1))


def stationary_error(obs, fix):
    """Check early ranges against a later fix, assuming a stationary phone."""
    ref = ecef(fix['lon'], fix['lat'], fix['ellipsoidM'])
    result = dict(pair_residual_m=round(abs(pair_error(obs, ref)), 2))
    fit = free_position(obs)
    if fit is not None:
        p, pdop = fit
        delta = p-ref
        lon, lat = fix['lon']*pi/180, fix['lat']*pi/180
        up = (cos(lon)*cos(lat), sin(lon)*cos(lat), sin(lat))
        height = float(delta @ up)
        horizontal = sqrt(max(0., float(delta @ delta)-height*height))
        result.update(pdop=round(pdop, 2), horizontal_m=round(horizontal, 2),
                      vertical_m=round(height, 2))
    return result


def reference(path, max_accuracy_m=None):
    with path.open('rb') as f:
        return {r['utcMs']: ecef(r['lon'], r['lat'], r['ellipsoidM']) for r in checkpoints(f)
                if r and r['type'] == 'fix' and not r['mock'] and 'ellipsoidM' in r
                and (max_accuracy_m is None or 0 <= r.get('accuracyM', -1) <= max_accuracy_m)}


class TrackTrial:
    """Search the entire known line. Use phone position only to score the result."""
    def __init__(self, path, height):
        import numpy as np
        self.np = np
        self.chain = np.arange(0., path.d[-1], 5.)
        self.track = np.array([ecef(*path.point(s), height) for s in self.chain])
        self.errors = {'strongest_2': [], 'strongest_3': [], 'all': []}
        self.height = height

    @classmethod
    def load(cls, book, name, height):
        from field_alignment import field_index
        lines, _ = field_index(book, 0, 0)
        matches = [p for p in lines if p.title == name]
        if len(matches) != 1:
            raise ValueError('supply the exact name of a field line')
        return cls(matches[0], height)

    def estimate(self, observations):
        # Observations arrive in decreasing C/N0 order. No schedule, last fix,
        # previous estimate or phone position restricts the search.
        np = self.np
        pr = np.array([m[2] for m in observations])
        x, y, z = np.array([m[3] for m in observations]).T
        a, b, c = self.track.T
        def distance(u, v):
            return np.sqrt((a[:, None]-u)**2 + (b[:, None]-v)**2 + (c[:, None]-z)**2)
        theta = distance(x, y) * (OMEGA / C)
        # Earth rotation during the signal's flight (first-order, <1 mm omitted).
        residual = pr - distance(x + y*theta, y - x*theta)
        out = {}
        for label, n in [('strongest_2', 2), ('strongest_3', 3), ('all', len(observations))]:
            if len(observations) >= n:
                # A free receiver clock is the mean residual at each site.
                out[label] = self.chain[np.argmin(residual[:, :n].var(axis=1))]
        return out

    def score(self, estimates, reference_xyz, max_distance_m=None):
        distance_sq = ((self.track - reference_xyz)**2).sum(axis=1)
        index = distance_sq.argmin()
        if max_distance_m is not None and distance_sq[index] > max_distance_m**2:
            return False
        for label, chain in estimates.items():
            self.errors[label].append(float(abs(chain - self.chain[index])))
        return True

    def result(self):
        return dict(ellipsoid_height_m=self.height, grid_m=5, length_m=int(self.chain[-1]),
                    along_track_disagreement_m={
                        label: dict(stats(v), within_100_m=sum(d <= 100 for d in v),
                                    at_least_1_km=sum(d >= 1000 for d in v))
                        for label, v in self.errors.items()})


def stationary_check(path, nav, fixes, windows):
    """Compare difference-only epochs with a fixed reference from the same session."""
    positions = [pos for t, pos in fixes.items() if not excluded(windows, t)]
    if not positions:
        raise ValueError('Stationary check needs phone fixes with ellipsoid height')
    center = tuple(map(median, zip(*positions)))
    errors = []
    for utc, obs in epochs(path, nav, differences_only=True):
        if len(obs) < 2 or excluded(windows, utc):
            continue
        # The strongest two signals are selected independently of the residual.
        errors.append(abs(pair_error(obs, center)))
    return dict(reference_scatter_3d_m=stats([dist(center, p) for p in positions]),
                absolute_range_difference_residual_m=stats(errors))


def report(path, trial=None, windows=(), *, max_accuracy_m=None, max_distance_m=None, interval_s=0,
           rinex=None, stationary=False):
    nav = rinex_orbits(rinex) if rinex else orbits(path)
    fixes = reference(path, max_accuracy_m)
    previous = None
    times = sorted(t for t in fixes if not excluded(windows, t))
    counts, residuals = Counter(), []
    for utc, obs in epochs(path, nav):
        if excluded(windows, utc):
            continue
        counts[len(obs)] += 1
        if not utc or len(obs) < 2:
            continue
        t = nearest(times, utc)
        if t is None or abs(t-utc) > 750:
            continue
        if trial and (not interval_s or previous is None or utc-previous >= 1000*interval_s):
            if trial.score(trial.estimate(obs), fixes[t], max_distance_m):
                previous = utc
        delta = [pr - geometric(fixes[t], xyz, 'transmit-ecef') for _, _, pr, xyz in obs]
        bias = sum(delta)/len(delta)
        residuals.append(sqrt(sum((v-bias)**2 for v in delta)/len(delta)))
    result = dict(satellites_with_complete_messages=len(nav), matched_satellites_per_epoch=dict(counts),
                  epochs_with_geometry_pair=sum(n for k, n in counts.items() if k >= 2),
                  clock_removed_rms_at_phone_fix_m=stats(residuals))
    if rinex:
        result['orbit_source'] = 'external_rinex_replay'
    if stationary:
        result['stationary_hypothesis'] = stationary_check(path, nav, fixes, windows)
    if trial:
        result['known_line'] = trial.result()
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--rinex', type=Path, help='local RINEX 3 navigation file for retrospective analysis')
    parser.add_argument('--stationary', action='store_true', help='check difference-only epochs assuming a fixed phone')
    parser.add_argument('--field-line', help='known field line for a raw range replay (requires numpy)')
    parser.add_argument('--height-m', type=float, help='assumed constant WGS84 ellipsoid height')
    parser.add_argument('--book', type=Path, default=Path(__file__).resolve().parents[2] / 'firmware/atlas_pro/travel.bin')
    parser.add_argument('--max-fix-accuracy-m', type=float, help='maximum reported error of reference fixes')
    parser.add_argument('--max-track-distance-m', type=float, help='score only references near the known line (3D)')
    parser.add_argument('--min-trial-interval-s', type=float, default=0, help='minimum time between scored searches')
    args = parse_with_windows(parser)
    for value in (args.max_fix_accuracy_m, args.max_track_distance_m, args.min_trial_interval_s):
        if value is not None and (not isfinite(value) or value < 0):
            parser.error('specify finite, nonnegative limits')
    if not args.field_line and (args.max_track_distance_m is not None or args.min_trial_interval_s):
        parser.error('track distance and trial interval require --field-line')
    if bool(args.field_line) != (args.height_m is not None):
        parser.error('specify --field-line and --height-m together')
    if args.height_m is not None and not -500 <= args.height_m <= 7000:
        parser.error('check --height-m')
    try:
        trial = TrackTrial.load(args.book, args.field_line, args.height_m) if args.field_line else None
        result = report(args.log, trial, args.exclude_utc, max_accuracy_m=args.max_fix_accuracy_m,
                        max_distance_m=args.max_track_distance_m, interval_s=args.min_trial_interval_s,
                        rinex=args.rinex, stationary=args.stationary)
        print(json.dumps(result, indent=2, allow_nan=False))
    except (ImportError, OSError, EOFError, ValueError, KeyError, TypeError, zlib.error) as error:
        parser.exit(1, f'{error}\n')
