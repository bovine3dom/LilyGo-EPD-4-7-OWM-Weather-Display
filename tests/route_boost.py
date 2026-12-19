#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Fit small log-odds corrections by the energy score of the whole route mixture."""
import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass
from math import exp, isfinite
from pathlib import Path
import struct

from fusion_lab import group, metrics


NAMES = ('age_s', 'speed_dmps', 'sigma_m', 'delay_s', 'second_gap', 'third_gap', 'services', 'leg_s', 'next_call_s')
UNITS = 2048
LIMIT = 12


@dataclass(frozen=True)
class Trial:
    cut: int
    badge: bool
    utc: int
    age: int
    partial: bool
    width: int
    prior: float
    boundary: float
    head: float
    tail: float
    diversity: float
    ranks: tuple
    features: tuple
    # Group reports by input and leg. These identifiers never enter the fit.
    leg: tuple[int, int] = (0, 0)

    def score(self, w):
        # Cross-group distances are essential: averaging the two energy
        # scores would turn a probabilistic mixture into a winner-takes-all fit.
        energy = (1-w)*self.head + w*self.tail - w*(1-w)*self.diversity
        i = 2 if w > self.boundary else 0
        return energy, (1-w)*self.ranks[i] + w*self.ranks[i+1]

    def gradient(self, w):
        # Gradient with respect to the additive log-odds correction. Use
        # the positive Gauss-Newton part of the Hessian for the tree fit.
        d = w*(1-w)
        return d*(self.tail-self.head+(2*w-1)*self.diversity), 2*self.diversity*d*d


def inputs(stream, recording=0):
    seen, counts, trials, launches = set(), Counter(), [], {}
    header = finished = None
    for line in stream:
        fields = line.split()
        if not fields:
            continue
        if finished is not None:
            raise ValueError('Trailing bank rows')
        if fields[0] == 'Bank':
            if header is not None or len(fields) != 4:
                raise ValueError('Expected one bank')
            header = tuple(map(int, fields[1:]))
            if header[0] not in (2, 6) or not 30 <= header[1] <= 86400 or header[1] % 15 or header[2] < 1:
                raise ValueError('Invalid bank layout')
        elif fields[0] == 'Finished':
            finished = int(fields[1])
        elif fields[0] == 'NoCourse':
            counts['no_course_cutoffs'] += 1
        elif fields[0] == 'Beam':
            leg, cut, badge, utc, age = map(int, fields[1:6])
            if not header or not (0 <= leg < header[2] and badge in (0, 1) and utc-age <= cut < utc):
                raise ValueError('Invalid service window')
            key = cut, badge, utc
            if key in seen:
                raise ValueError('Duplicate forecast')
            seen.add(key)
            status = fields[6]
            source = 'badge' if badge else 'phone'
            if status in ('missing', 'narrow'):
                counts[source+'_'+status] += 1
                continue
            n = int(fields[7])
            p, b, a, z, d, *ranks = map(float, fields[8:17])
            x = tuple(map(int, fields[17:]))
            if (not (status in ('0', '1') and (n == header[0] == 2 or 3 <= n <= header[0]) and 0 < p <= b+1e-8 and 0 < b <= 1)
                    or not all(isfinite(v) and v >= 0 for v in (a, z, d)) or len(ranks) != 4
                    or not all(0 <= v <= 1.00001 for v in ranks) or len(x) != len(NAMES)
                    or x[0] != (0 if n == 2 else age//1000) or any(not -32768 <= v <= 32767 for v in x)):
                raise ValueError('Invalid conditional distribution')
            # The starting odds and features must be identical across all
            # horizons and both receivers. Age is dynamic in the wider bank.
            launch = (leg, utc-age, n, p, b, x[1:])
            if launches.setdefault(cut, launch) != launch:
                raise ValueError('A forecast target changed the launch features')
            trials.append(Trial(cut, bool(badge), utc, age, status == '1', n, p, b, a, z, d,
                                tuple(ranks), x, (recording, leg)))
        else:
            raise ValueError('Unknown bank record')
    if not header or finished != header[2] or not trials:
        raise ValueError('Incomplete route experiment')
    return trials, counts


def correction(model, x):
    raw = sum(left if x[k] <= split else right for k, split, left, right in model)
    return max(-UNITS, min(UNITS, raw))/UNITS


def mix(prior, delta):
    odds = prior*exp(delta)
    return odds/(1-prior+odds)


def fit(rows, constant=False):
    # One receiver for training. The independent receiver is for scoring.
    # Weight origins equally even when some have many available horizons.
    rows = [r for r in rows if not r.badge]
    freq = Counter(r.cut for r in rows)
    if len(freq) < 12:
        raise ValueError('Need at least twelve separate forecast origins')
    columns = []
    if not constant:
        for k in range(len(NAMES)):
            order = sorted(range(len(rows)), key=lambda i: rows[i].features[k])
            columns.append((k, order))
    model = []
    for _ in range(LIMIT):
        stats = []
        for r in rows:
            w = mix(r.prior, correction(model, r.features))
            g, h = r.gradient(w)
            stats.append((g/freq[r.cut], h/freq[r.cut]))
        g = sum(x for x, _ in stats)
        h = sum(x for _, x in stats)
        if h <= 0:
            break
        penalty = .2*h
        # The depth-zero competitor has exactly the same learning rate,
        # regularisation, rounding, trust limit and iteration count.
        def leaf(s, v):
            return round(UNITS*.12*max(-1., min(1., -s/(v+penalty))))
        best, stump = g*g/(h+penalty), (0, 0, leaf(g, h), leaf(g, h))
        for k, order in columns:
            left_g = left_h = 0.
            used = Counter()
            right = len(freq)
            for i, j in zip(order, order[1:]):
                gi, hi = stats[i]
                left_g += gi
                left_h += hi
                r = rows[i]
                used[r.cut] += 1
                right -= used[r.cut] == freq[r.cut]
                if r.features[k] == rows[j].features[k] or min(len(used), right) < 6:
                    continue
                score = left_g**2/(left_h+penalty)+(g-left_g)**2/(h-left_h+penalty)
                if score > best:
                    best = score
                    stump = k, r.features[k], leaf(left_g, left_h), leaf(g-left_g, h-left_h)
        if stump[2:] == (0, 0):
            break
        model.append(stump)
    return model


def scaled(model, fraction):
    # Quantize before validation. The badge needs no extra parameters.
    return [(k, s, round(a*fraction), round(b*fraction)) for k, s, a, b in model]


def shrink(training):
    """Estimate the correction strength on the training journeys alone.

    Leave out a complete leg, refit, then score the omitted leg. Give each
    leg one vote and each origin in that leg the same share. Observations
    from one long sleeper can otherwise dominate both fit and validation.
    """
    phone = [r for r in training if not r.badge]
    legs = sorted({r.leg for r in phone})
    if len(legs) < 2:
        raise ValueError('Need separate legs for internal validation')
    # Evaluate the integer coefficients the production scorer would see.
    losses = [0.] * 33
    for leg in legs:
        train = [r for r in phone if r.leg != leg]
        valid = [r for r in phone if r.leg == leg]
        disjoint_leg(train, valid)
        model = fit(train)
        counts = Counter(r.cut for r in valid)
        for k in range(len(losses)):
            nodes = scaled(model, k/32)
            for r in valid:
                w = mix(r.prior, correction(nodes, r.features))
                losses[k] += r.score(w)[0]/(len(legs)*len(counts)*counts[r.cut])
    return min(range(len(losses)), key=losses.__getitem__)/32


def disjoint_leg(train, valid):
    # Neighbouring forecasts overlap. An input or target inside the held
    # leg would leak evidence even if it had a different cutoff time.
    start, end = min(r.utc-r.age for r in valid), max(r.utc for r in valid)
    if any(r.utc >= start and r.utc-r.age <= end for r in train):
        raise ValueError('Overlapping leg clocks')


def disjoint(training, test):
    # Use separate recordings. Keep the whole time range of each journey
    # together, including gaps and the prefixes of overlapping forecasts.
    def span(rows):
        return min(r.utc-r.age for r in rows), max(r.utc for r in rows)
    a, b = span(training)
    c, d = span(test)
    if a <= d and c <= b:
        raise ValueError('Use separate journeys for training and evaluation')


def report(rows, model, scalar):
    groups = defaultdict(list)
    for r in rows:
        for label, mass in [('lead' if r.width == 2 else 'two', 0), ('pair' if r.width == 2 else 'wide', r.prior),
                            ('constant', mix(r.prior, correction(scalar, r.features))),
                            ('tree', mix(r.prior, correction(model, r.features)))]:
            for section in ('all', group(r.age), 'leg-%d.%d' % r.leg):
                key = 'badge' if r.badge else 'phone', 'partial' if r.partial else 'complete', section, label
                groups[key].append(r.score(mass))
    print('receiver scope age model n mean_ES_m coverage_50/80/90/95')
    for key, items in sorted(groups.items()):
        print(*key, len(items), *(round(x, 2) for x in metrics(items)))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--train', nargs='+', type=Path, required=True)
    p.add_argument('--test', nargs='+', type=Path, required=True)
    p.add_argument('--shrink', action='store_true', help='Fit the strength by leaving out one training leg at a time')
    p.add_argument('--output', type=Path, help='Private little-endian Q11 tree table for the inference probe')
    args = p.parse_args()

    def read(paths):
        rows, counts, origins = [], Counter(), set()
        for recording, path in enumerate(paths):
            with path.open() as stream:
                part, skipped = inputs(stream, recording)
            part_origins = {r.cut for r in part}
            if origins & part_origins:
                raise ValueError('Duplicate cutoffs in the same split')
            origins.update(part_origins)
            rows.extend(part)
            counts.update(skipped)
        print('Origins', len({r.cut for r in rows}), 'counts', dict(counts))
        return rows
    training = read(args.train)
    model, scalar = fit(training), fit(training, constant=True)
    if args.shrink:
        strength = shrink(training)
        model = scaled(model, strength)
        print('Training-leg strength', strength)
    print('Trees', len(model), 'bytes', 8*len(model), 'splits', dict(Counter(NAMES[k] for k, *_ in model)))
    test = read(args.test)
    disjoint(training, test)
    if len({r.width == 2 for r in training+test}) != 1:
        raise ValueError('Keep pair and wide experiments separate')
    report(test, model, scalar)
    if args.output:
        tag = b'RP01' if training[0].width == 2 else b'RW01'
        with args.output.open('wb') as stream:
            stream.write(tag + b''.join(struct.pack('<Hhhh', *node) for node in model))


if __name__ == '__main__':
    main()
