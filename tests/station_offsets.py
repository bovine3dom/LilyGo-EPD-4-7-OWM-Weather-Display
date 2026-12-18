#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check whether a previous stop predicts the next one. Use private --offsets results."""
import argparse
from collections import defaultdict
from dataclasses import dataclass
from math import hypot, isfinite, sqrt
from pathlib import Path
from statistics import NormalDist, correlation, fmean, median
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'ridebook'))
from score_cloud import coverage, radial_rank, score, R68


@dataclass
class Station:
    seq: int
    previous: int
    x: float
    y: float
    east: float
    dx: float
    dy: float
    turn: float
    rails: list
    name: str
    nx: float = 0
    ny: float = 0

    def local(self, x, y):
        x, y = (x-self.x)*self.east, y-self.y
        return self.dx*x + self.dy*y, self.dx*y - self.dy*x

    @classmethod
    def read(cls, t):
        n = int(t[10])
        first = 13 if n else 11
        end = first + 6*n
        rails = [tuple(map(float, t[i:i+6])) for i in range(first, end, 6)]
        return cls(int(t[2]), int(t[3]), *map(float, t[4:10]), rails,
                   ' '.join(t[end:]), *map(float, t[11:first]))

    def points(self, along):
        # Follow the same linear rail sections as PlatformTracks::along.
        # Censor the tails at the end of the common ordered section.
        if not self.rails:
            return [(along, 0.)]
        side = 4 if along > 0 else 2
        length = abs(along)/hypot(self.ny*self.east, self.nx)
        length = min(length, *(r[side] for r in self.rails))
        slopes = [r[side+1]/r[side] if r[side] else 0 for r in self.rails]
        for i in range(1, len(slopes)):
            a, b = self.rails[i-1:i+1]
            closing = (slopes[i-1]-slopes[i])*(self.nx**2+self.ny**2)
            if closing > 0:
                gap = (b[0]-a[0])*self.nx + (b[1]-a[1])*self.ny
                length = min(length, max(0., (gap-2)/closing))
        delta = length if along > 0 else -length
        return [self.local(r[0]+delta*self.ny+length*k*self.nx,
                           r[1]-delta*self.nx+length*k*self.ny)
                for r, k in zip(self.rails, slopes)]


@dataclass
class Sample:
    utc: int
    along: float
    cross: float
    sigma: float


def episodes(samples):
    groups = []
    for r in sorted(samples, key=lambda x: x.utc):
        if not groups or r.utc-groups[-1][-1].utc > 15000:
            groups.append([])
        groups[-1].append(r)
    return [g for g in groups if len(g) >= 3 and g[-1].utc-g[0].utc >= 5000]


def read(stream, radius=300, speed=1):
    # Diagnostic inclusion only. Keep the scoring epochs out of visit
    # selection and out of the estimate used at the following stop.
    stations = defaultdict(dict)
    samples, targets = defaultdict(list), defaultdict(list)
    for line in stream:
        t = line.split()
        if not t:
            continue
        if t[0] == 'Stop':
            s = Station.read(t)
            stations[int(t[1])][s.seq] = s
        if t[0] != 'Offset':
            continue
        _, leg, source, utc, x, y, v, sigma = t
        leg, x, y, sigma = int(leg), float(x), float(y), float(sigma)
        if not all(map(isfinite, (x, y, sigma))) or sigma <= 0:
            continue
        if source in ('R', 'B'):
            targets[leg, source].append((int(utc), x, y, sigma))
            continue
        if source != 'P' or not 0 <= float(v) < speed:
            continue
        places = stations[leg].values()
        if not places:
            continue
        s = min(places, key=lambda p: hypot((x-p.x)*p.east, y-p.y))
        a, c = s.local(x, y)
        if hypot(a, c) <= radius:
            samples[leg, s.seq].append(Sample(int(utc), a, c, sigma))
    return stations, samples, targets


def visits(stations, samples, targets):
    for leg, calls in stations.items():
        for seq, stop in calls.items():
            groups = episodes(samples[leg, seq])
            if not groups:
                continue
            g = max(groups, key=len)
            start, end = g[0].utc, g[-1].utc
            # Use one vote per call, even on a 20-minute hold. Repeated
            # observations can share a bias. Keep the single-fix scale.
            centre = Sample((start+end)//2, median(r.along for r in g), median(r.cross for r in g),
                            median(r.sigma for r in g))
            refs = {}
            for k in ('R', 'B'):
                available = [r for r in targets[leg, k] if start <= r[0] <= end]
                if available:
                    utc, x, y, sigma = min(available, key=lambda r: abs(r[0]-centre.utc))
                    refs[k] = Sample(utc, *stop.local(x, y), sigma)
            yield leg, stop, centre, refs, start, end


def pairs(visits):
    # Require the preceding public call on this exact train. Both calls
    # need approach and exit geometry. This also excludes the two termini.
    known = {}
    for leg, stop, centre, refs, start, end in visits:
        previous = known.get((leg, stop.previous))
        if previous and stop.turn and previous[0].turn and previous[2] < start:
            prior, fix, last = previous
            sign = -1 if prior.turn < 0 else 1
            yield leg, stop, Sample(last, sign*fix.along, fix.cross, fix.sigma), centre, refs
        known[leg, stop.seq] = stop, centre, end


def cloud(stop, shift, sigma):
    # Conditional on the stop. Use the same lateral tracks in both arms.
    tracks = len(stop.rails) or 1
    n = min(32, 192//tracks) if sigma else 1
    quantiles = [NormalDist().inv_cdf((i+.5)/n) for i in range(n)]
    return [(x, y, 1/(n*tracks), k)
            for z in quantiles for k, (x, y) in enumerate(stop.points(shift+sigma*z))]


def compare(stop, prior, ref, fraction, scatter):
    # Joint Gaussian for two stops. Only a fraction of the variance
    # travels with the carriage. Include uncertainty in the prior fix.
    gain = fraction*scatter**2/(scatter**2+prior.sigma**2) if fraction else 0.
    shift = gain*prior.along if fraction else 0.
    points = cloud(stop, shift, scatter*sqrt(1-fraction*gain))
    # Use the lower median track as on the badge.
    rails = stop.points(shift)
    a, c = rails[(len(rails)-1)//2]
    error = hypot(ref.along-a, ref.cross-c)
    rank = radial_rank(points, a, c, error, ref.sigma)
    return dict(radius_m=ref.sigma*R68, radial_rank=rank), ref.along, ref.cross, points


def report(stream, args):
    calls = list(visits(*read(stream, args.radius, args.speed)))
    print('leg seq name tracks turn duration_s along_m cross_m sigma_m references')
    for leg, stop, centre, refs, start, end in calls:
        print(leg, stop.seq, stop.name, len(stop.rails), round(stop.turn, 2), round((end-start)/1000),
              *(round(v, 1) for v in (centre.along, centre.cross, centre.sigma)), ''.join(refs) or '-')
    linked = list(pairs(calls))
    platforms = [(s, refs) for _, s, _, refs, _, _ in calls if s.turn and s.rails]
    print('Calls:', len(calls), 'pairs:', len(linked), 'multi-track calls:', len(platforms))
    for key in ('R', 'B'):
        print(key, 'missing pair references:', sum(key not in row[-1] for row in linked),
              'missing platform references:', sum(key not in refs for _, refs in platforms))
    if len(linked) > 2:
        a = [r[2].along for r in linked]
        b = [r[3].along for r in linked]
        if len(set(a)) > 1 and len(set(b)) > 1:
            print('Adjacent correlation:', round(correlation(a, b), 3))
    matches, groups = [], defaultdict(list)
    for _, stop, prior, _, refs in linked:
        for source, ref in refs.items():
            age = (ref.utc-prior.utc)/1000
            for fraction in (0., .5, 1.):
                item = compare(stop, prior, ref, fraction, args.scatter)
                matches.append(item)
                for band in ('all', '<300s' if age < 300 else '300-599s' if age < 600 else '600s+'):
                    groups['paired', source, band, fraction].append(item[0])
    # Independent question: condition on a known call with mapped platforms,
    # without using any earlier fix. Vary only the along-platform spread.
    for stop, refs in platforms:
        for source, ref in refs.items():
            for width in (0., args.scatter):
                item = compare(stop, None, ref, 0., width)
                matches.append(item)
                groups['platform', source, 'no-fix', width].append(item[0])
    if matches:
        score(matches)
    print('test receiver age fraction_or_sigma_m samples mean_ES_m coverage_50/80/90/95')
    for key, rows in sorted(groups.items()):
        print(*key, len(rows), round(fmean(r['energy_m'] for r in rows), 2),
              '/'.join(map(str, coverage(rows).values())))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('files', nargs='+', type=argparse.FileType('r', encoding='latin-1'))
    parser.add_argument('--radius', type=float, default=300)
    parser.add_argument('--speed', type=float, default=1)
    parser.add_argument('--scatter', type=float, default=30)
    args = parser.parse_args()
    if not all(isfinite(x) and x > 0 for x in (args.scatter, args.speed, args.radius)):
        parser.error('Use positive finite distances and speeds')
    for stream in args.files:
        print(Path(stream.name).name)
        report(stream, args)
