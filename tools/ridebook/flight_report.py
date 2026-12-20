#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Review a badge ride log offline. Report aggregate measurements without coordinates, times or service IDs."""
import argparse
from bisect import bisect_left
from collections import Counter
import json
from math import ceil, hypot
from pathlib import Path
from statistics import fmean, median

from decode_flight import motion_quality, slots
from phone_link import acquisition_name

U32 = (1 << 32) - 1
MISSING_XY = -(1 << 31)
HORIZONS = ('under 10 s', '10 to <60 s', '1 to <5 min', '5 to <30 min', '30 min or more')


def elapsed(a, b):
    return (b.ms - a.ms) & U32


def adjacent(a, b, limit):
    """Use device ticks across wrap. A dated clock step or sleep can split a sequence."""
    if a is None or a.boot != b.boot or elapsed(a, b) > limit:
        return False
    return not (a.utc and b.utc) or abs((b.utc - a.utc) * 1000 - elapsed(a, b)) <= 2000


def xy(r):
    return r.x_m != MISSING_XY and r.y_m != MISSING_XY


def stats(values):
    if not values:
        return dict(n=0, median=None, p95=None)
    values = sorted(values)
    return dict(n=len(values), median=round(median(values), 2), p95=round(values[ceil(.95 * len(values)) - 1], 2))


def level(r):
    if not r.systems or r.listed == 255 or not (0 <= r.good_signals <= r.signals <= r.listed and 0 <= r.quality <= 6):
        return 'missing'
    if r.signals >= 4 and (1 <= r.quality <= 5 or r.good_signals >= 2):
        return 'strong'
    return 'zero' if r.quality in (0, 6) and r.signals == 0 else 'other'


class Radio:
    def __init__(self):
        self.count = Counter()
        self.bounds = Counter()
        self.durations = []
        self.start = self.last = None
        self.entry = False

    def finish(self, exit_seen=False):
        if self.start is not None:
            span = elapsed(self.start, self.last)
            if span >= 15000:
                self.durations.append(span / 1000)
                self.bounds[{(True, True): 'both', (True, False): 'entry_only',
                             (False, True): 'exit_only', (False, False): 'neither'}[self.entry, exit_seen]] += 1
        self.start = self.last = None

    def feed(self, row):
        if not adjacent(self.last, row, 16000):
            self.finish()
        state = level(row)
        self.count[state] += 1
        if state == 'zero' and self.start is None:
            self.entry = self.last is not None and level(self.last) == 'strong'
            self.start = row
        elif state != 'zero' and self.start is not None:
            self.finish(state == 'strong')
        self.last = row


class Errors:
    def __init__(self):
        self.n = 0
        self.position, self.speed, self.schedule, self.z = [], [], [], []

    def add(self, r):
        self.n += 1
        if r.flags & 16 and r.measured_chain_or_unused_m >= 0:
            error = abs(r.measured_chain_or_unused_m - r.prior_chain_m)
            self.position.append(error)
            if r.spread_m < 65535 and 0 < r.sigma_m < 255:
                self.z.append(error / hypot(r.spread_m, r.sigma_m))
        if r.measured_dmps >= 0:
            if r.predicted_dmps >= 0:
                self.speed.append(abs(r.predicted_dmps - r.measured_dmps) / 10)
            if r.scheduled_dmps >= 0:
                self.schedule.append(abs(r.scheduled_dmps - r.measured_dmps) / 10)

    def result(self):
        return dict(priors=self.n, abs_chain_m=stats(self.position), abs_speed_mps=stats(self.speed),
                    abs_schedule_speed_mps=stats(self.schedule), with_spread=len(self.z),
                    within_one_spread=sum(z <= 1 for z in self.z), within_two_spreads=sum(z <= 2 for z in self.z))


class Choices:
    def __init__(self):
        self.rank = Counter()
        self.clear()

    def clear(self):
        self.snapshot = None
        self.keys = {}

    def feed(self, r):
        if r.kind == 8:  # merged picker, up to three rows per snapshot
            if self.snapshot is None or r.ms != self.snapshot.ms:
                self.keys = {}
            self.snapshot = r
            self.keys[r.x_m] = (r.line, r.run, r.date)
        elif r.kind == 4:
            p = self.snapshot
            if r.flags & 32:
                label = 'change_trains'
            elif not (r.flags & 1):
                label = 'return_to_automatic'
            # Type 8 UTC belongs to the underlying observation. Use the independent device ticks here.
            elif (p is None or elapsed(p, r) == 0 or elapsed(p, r) > 120000 or p.flags & 5 or
                  set(self.keys) != set(range(min(3, p.candidates)))):
                label = 'no_recent_blind_list'
            else:
                label = 'no_exact_section_key_in_logged_top_three'
                for rank, key in self.keys.items():
                    if key == (r.line, r.run, r.date):
                        label = f'rank_{rank + 1}'
                        break
            self.rank[label] += 1
            self.clear()


def still_steps(blocks):
    """Compare motion at different separations within a continuous run of fixes."""
    lags = {5: 2, 30: 3, 120: 5, 600: 10}  # separation and tolerance in seconds
    values = {s: [] for s in lags}
    for block in blocks:
        ticks = [p.ms for p in block]
        for i, a in enumerate(block):
            for seconds, tolerance in lags.items():
                target = a.ms + 1000*seconds
                j = bisect_left(ticks, target, i+1)
                if j == len(ticks) or target-ticks[j-1] < ticks[j]-target:
                    j -= 1
                b = block[j]
                if abs(b.ms-target) <= 1000*tolerance:
                    values[seconds].append(hypot(a.x_m-b.x_m, a.y_m-b.y_m))
    return {f'{s}s': stats(distances) for s, distances in values.items()}


def repeated_motion(blocks):
    """Count runs of the same metre cell and speed as the receiver clock advances."""
    runs = longest = implied = 0
    for block in blocks:
        duration = 0
        for a, b in zip(block, block[1:]):
            dt = (b.receiver_tod_ms-a.receiver_tod_ms) % 86400000
            if (a.measured_dmps >= 14 and a.measured_dmps == b.measured_dmps and
                    (a.x_m, a.y_m) == (b.x_m, b.y_m) and
                    max(a.receiver_tod_ms, b.receiver_tod_ms) < 86400000 and
                    0 < dt <= 6500 and 0 < elapsed(a, b) <= 6500):
                runs += duration == 0
                duration += dt
                longest = max(longest, duration)
                implied = max(implied, duration*a.measured_dmps)
            else:
                duration = 0
    return dict(runs=runs, longest_s=longest/1000, max_implied_m=round(implied/10000, 2))


def stationary(data, start_s, end_s):
    """Check a known stationary interval in one boot. Distances measure scatter around the median."""
    if not 0 <= start_s < end_s <= U32//1000:
        raise ValueError('supply increasing non-negative seconds from one boot')
    boot = prior = None
    samples, marked, speeds, predicted = [], [], [], []
    raw = Counter()
    expected = with_fix = changes = departures = arrivals = checks = confirmed = count = 0
    radio = Radio()
    blocks = [[]]

    def end_block():
        if blocks[-1]:
            blocks.append([])

    for r in slots(data):
        if r is None or r.kind in (5, 13):
            prior = None
            end_block()
            radio.finish()
            continue
        if not start_s*1000 <= r.ms < end_s*1000:
            continue
        if boot is not None and boot != r.boot:
            raise ValueError('select a stationary interval from one boot')
        boot = r.boot
        count += 1
        if r.kind == 1:
            if xy(r):
                samples.append((r.x_m, r.y_m))
                if blocks[-1] and not adjacent(blocks[-1][-1], r, 16000):
                    end_block()
                blocks[-1].append(r)
            else:
                end_block()
            if r.measured_dmps >= 0:
                speeds.append(r.measured_dmps/10)
            checks += bool(r.flags & 32)
        if r.kind == 6:
            if r.flags & 16:
                departures += 1
            else:
                arrivals += 1
        if r.kind != 2:
            continue
        radio.feed(r)
        if not 1 <= r.quality <= 5:
            end_block()
        confirmed += bool(r.flags & 2 and not r.flags & 1)
        if xy(r):
            marked.append((r.x_m, r.y_m))
            if r.flags & 64 and r.predicted_dmps >= 0:
                predicted.append(r.predicted_dmps/10)
        # Interpolate receiver state only between consecutive, valid
        # reports. Missing samples supply neither outage nor lock time.
        if 0 <= r.quality <= 6:
            locked = 1 <= r.quality <= 5
            raw['fix' if locked else 'no_fix'] += 1
            if adjacent(prior, r, 16000):
                earlier = 1 <= prior.quality <= 5
                dt = elapsed(prior, r)
                expected += dt
                with_fix += dt*(int(locked)+int(earlier))/2
                changes += locked != earlier
            prior = r
        else:
            prior = None
    if not count:
        raise ValueError('no records in this interval')
    radio.finish()

    def extremes(values):
        return dict(stats(values), maximum=round(max(values), 2) if values else None)

    def scatter(points):
        if len(points) < 2:
            return extremes([])
        x, y = (median(axis) for axis in zip(*points))
        return extremes([hypot(a-x, b-y) for a, b in points])

    return dict(observed_s=expected/1000, fix_s=with_fix/1000, transitions=changes, reports=dict(raw),
                raw_scatter_m=scatter(samples), marker_scatter_m=scatter(marked),
                raw_displacement_m=still_steps(blocks), repeated_motion=repeated_motion(blocks),
                sigma_m=stats([r.sigma_m for block in blocks for r in block if 0 < r.sigma_m < 255]),
                speed_mps=extremes(speeds), predicted_mps=extremes(predicted),
                raw_over_2mps=sum(s > 2 for s in speeds), marker_over_2mps=sum(s > 2 for s in predicted),
                zero_signal_span_s=stats(radio.durations), auto_confirmed_samples=confirmed,
                arrivals=arrivals, departures=departures, departure_checks=checks)


def energy_summary(rows):
    # Type 18 stores scores and spreads in centimetres. The position
    # and speed field names in the generic decoder refer to type 1.
    valid = [r for r in rows if r.flags & 16]
    out = dict(n=len(valid), unavailable=len(rows)-len(valid),
               compute_ms=stats([r.receiver_tod_ms / 1000 for r in rows]))
    if valid:
        out.update(mean_energy_m=fmean(r.x_m for r in valid)/100,
                   mean_raw_m=fmean(r.y_m for r in valid)/100,
                   mean_spread_m=fmean(r.measured_chain_or_unused_m for r in valid)/100,
                   mean_predictive_spread_m=fmean(r.prior_chain_m for r in valid)/100,
                   sharp=sum(r.measured_chain_or_unused_m >= 400*.88622692545*r.sigma_m for r in valid),
                   service=sum(bool(r.flags & 32) for r in valid),
                   graph=sum(bool(r.flags & 64) for r in valid),
                   timetable_start=sum(bool(r.flags & 128) for r in valid),
                   with_radio=sum(r.scheduled_dmps > 0 for r in valid),
                   with_shadow=sum(r.predicted_dmps > 0 for r in valid))
    return out


def assist_summary(decisions):
    # Wait decisions are sampled. Both channels can be cooling down.
    out = {}
    for action, name in enumerate(('wait', 'check', 'gps')):
        rows = [r for r in decisions if r.flags & 3 == action]
        if not rows:
            continue
        # Type 29 values are rounded to tenths of a metre. Ties in the
        # recording can include small, strictly positive decisions.
        def lower_value(r):
            if r.flags & 16:  # value of the reserved window includes the future gain
                return False
            chosen = (0, r.y_m, r.x_m)[action]
            return chosen < max(0, r.x_m if not r.measured_chain_or_unused_m else 0,
                                r.y_m if not r.prior_chain_m else 0)

        out[name] = dict(n=len(rows), endurance=sum(bool(r.flags & 8) for r in rows),
                         views=dict(Counter(r.view for r in rows)), lower_value=sum(map(lower_value, rows)),
                         reviews=sum(bool(r.flags & 32) for r in rows),
                         reservations_s=dict(Counter(r.course_deg for r in rows if r.flags & 48 == 48)),
                         departure_offers_s=dict(Counter(r.quality for r in rows if r.flags & 32 and r.quality > 0)),
                         exit_offers_s=dict(Counter(r.signals for r in rows if r.flags & 32 and r.signals > 0)),
                         gps_blocked=sum(r.measured_chain_or_unused_m > 0 for r in rows),
                         check_blocked=sum(r.prior_chain_m > 0 for r in rows),
                         positive_gps_blocked=sum(r.x_m > 0 and r.measured_chain_or_unused_m > 0 for r in rows),
                         positive_check_blocked=sum(r.y_m > 0 and r.prior_chain_m > 0 for r in rows),
                         mean_gps_value_m=fmean(r.x_m for r in rows)/10,
                         mean_check_value_m=fmean(r.y_m for r in rows)/10,
                         peak_surprise=max(r.measured_dmps for r in rows)/1000,
                         peak_call=max(r.scheduled_dmps for r in rows)/1000)
    return out


def acquisition_summary(replies):
    # Automatic Locate only. History, checks and manual commands have
    # different status fields. A refusal can still deliver a cached fix.
    counts = Counter(acquisition_name(r.quality) for r in replies)
    return dict(replies=len(replies), positions=sum(bool(r.flags & 8) for r in replies),
                outcomes=dict(counts), acquired=counts['acquired'],
                misses=counts['no_fix'] + counts['wide'] + counts['stale'])


def report(data):
    kinds, boots, replies = Counter(), set(), []
    decisions = []
    gps = Counter(dict.fromkeys(('epochs', 'dated', 'doppler', 'aligned', 'without_projection', 'repeated_epochs',
                                 'phone', 'phone_speed_sigma', 'phone_bearing_sigma'), 0))
    ages = [Errors() for _ in HORIZONS]
    radio, choices = Radio(), Choices()
    last_rf = boot = None
    recent = {}
    distances, separations, horizons = [], [], []
    scores = []
    accepted_rf, shifts = 0, []
    damaged = no_marker = arrivals = departures = markers = 0
    for r in slots(data):
        if r is None or r.boot != boot or r.kind == 5:
            radio.finish()
            choices.clear()
            last_rf = None
            recent.clear()
        if r is None:
            damaged += 1
            continue
        kinds[r.kind] += 1
        boot = r.boot
        boots.add(boot)
        if r.kind == 19 and r.flags & 7 == 2:
            replies.append(r)
        if r.kind == 29:
            decisions.append(r)
            continue
        if r.kind == 18:
            scores.append(r)
            continue
        choices.feed(r)
        if r.kind == 4:
            last_rf = None  # The rider can change the map between the snapshot and the returning fix.
        if r.kind == 6:
            if r.flags & 16:
                departures += 1
            else:
                arrivals += 1
        if r.kind == 2:
            radio.feed(r)
            last_rf = r
            markers += xy(r)
            if r.flags & 4:
                accepted_rf += 1
                if r.flags & 16:
                    shifts.append(r.measured_chain_or_unused_m)
        if r.kind != 1:
            continue
        phone = bool(r.flags & 64)
        last_fix = recent.get(phone)
        if (last_fix is not None and r.receiver_tod_ms < 86400000 and r.receiver_tod_ms == last_fix.receiver_tod_ms
                and elapsed(last_fix, r) <= 15000):
            gps['repeated_epochs'] += 1
            continue
        recent[phone] = r
        if phone:
            gps['phone'] += 1
            speed, bearing = motion_quality(r)
            gps['phone_speed_sigma'] += speed is not None
            gps['phone_bearing_sigma'] += bearing is not None
        gps['epochs'] += 1
        gps['dated'] += bool(r.utc)
        gps['doppler'] += r.measured_dmps >= 0
        gps['aligned'] += bool(r.flags & 16 and r.measured_chain_or_unused_m >= 0)
        gps['without_projection'] += r.measured_chain_or_unused_m < 0
        if r.prior_chain_m >= 0 and r.age_ms != U32:
            bucket = sum(r.age_ms >= ms for ms in (10000, 60000, 300000, 1800000))
            ages[bucket].add(r)
        # Cross-section check. Score the last *earlier* displayed point once, even if the new raw fix is off the selected line.
        if (xy(r) and adjacent(last_rf, r, 12000) and elapsed(last_rf, r) > 0 and
                10000 <= last_rf.age_ms < U32):
            horizons.append(last_rf.age_ms / 1000)
            if xy(last_rf):
                distances.append(hypot(r.x_m - last_rf.x_m, r.y_m - last_rf.y_m))
                separations.append(elapsed(last_rf, r) / 1000)
            else:
                no_marker += 1
        last_rf = None
    radio.finish()
    return dict(record_slots=sum(kinds.values()) + damaged, damaged_slots=damaged, boots=len(boots), kinds=dict(kinds),
                gps=dict(gps), radio_samples=dict(radio.count), radio_with_marker=markers, zero_signal_edges=dict(radio.bounds),
                radio_updates=dict(accepted=accepted_rf, absolute_shift_m=stats([abs(x) for x in shifts]),
                                   back_over_25m=sum(x < -25 for x in shifts), max_back_m=max([0]+[-x for x in shifts])),
                observed_zero_span_s=stats(radio.durations), station_events=dict(arrivals=arrivals, departures=departures),
                assist=assist_summary(decisions), acquisition=acquisition_summary(replies),
                live_energy=energy_summary(scores), choices=dict(choices.rank), prior_errors={k: v.result() for k, v in zip(HORIZONS, ages)},
                gap_returns=dict(prior_age_s=stats(horizons), without_marker=no_marker,
                                 marker_to_next_raw_fix_m=stats(distances), time_between_points_s=stats(separations)))


def display(out):
    def get(k):
        return out['gps'].get(k, 0)

    def error(s, unit):
        return f"median {s['median']} {unit} (n={s['n']})" if s['n'] else 'unavailable'

    print(f"Record slots: {out['record_slots']} ({out['damaged_slots']} damaged). Boots: {out['boots']}. "
          f"{get('epochs')} sampled GPS fixes, {get('aligned')} aligned, {get('without_projection')} without a timetable path.")
    n = sum(out['radio_samples'].values())
    print(f"{out['radio_with_marker']}/{n} radio snapshots had a map marker. "
          f"Sustained zero-signal intervals: {out['observed_zero_span_s']['n']} ({out['zero_signal_edges'].get('both', 0)} bracketed at both ends).")
    seen = False
    for age, e in out['prior_errors'].items():
        if e['priors']:
            seen = True
            print(f"Prior age {age}: {e['priors']} forecasts; absolute along-track error {error(e['abs_chain_m'], 'm')}; "
                  f"absolute speed error {error(e['abs_speed_mps'], 'm/s')}.")
    if not seen:
        print('No same-epoch timetable forecasts to score.')
    for action, group in out['assist'].items():
        print(f"Assist {action}: {group['n']} records. Positive value during cooldown: "
              f"GPS {group['positive_gps_blocked']}, check {group['positive_check_blocked']}. "
              f"Lower value than an available option: {group['lower_value']}.")
    a = out['acquisition']
    if a['replies']:
        print(f"Automatic GPS: {a['replies']} replies, {a['positions']} positions. "
              f"Acquisition: {a['acquired']} successes, {a['misses']} misses. Outcomes: {a['outcomes']}.")
    e = out['live_energy']
    if e['n']:
        print(f"Live 2D energy score: {e['mean_energy_m']:.1f} m over {e['n']} returns "
              f"({e['sharp']} sharp, {e['unavailable']} unavailable).")
    g = out['gap_returns']
    print(f"GPS returns paired with an earlier gap snapshot: {g['prior_age_s']['n']} ({g['without_marker']} without a marker).")
    if g['marker_to_next_raw_fix_m']['n']:
        print(f"Last gap marker to next raw fix: median {g['marker_to_next_raw_fix_m']['median']} m; "
              f"median time between points {g['time_between_points_s']['median']} s.")
    print(f"Measured station events: {out['station_events']['arrivals']} arrivals, {out['station_events']['departures']} departures.")
    if out['choices']:
        print('Rider choices against the earlier picker:', json.dumps(out['choices'], sort_keys=True))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('capture', type=Path)
    p.add_argument('--json', action='store_true', help='include counts, percentiles and uncertainty checks')
    p.add_argument('--still', type=int, nargs=2, metavar=('START', 'END'),
                   help='report a stationary interval in seconds since boot, as JSON')
    a = p.parse_args()
    try:
        data = a.capture.read_bytes()
        result = stationary(data, *a.still) if a.still else report(data)
    except (ValueError, OSError) as exc:
        p.exit(2, f'{exc}\n')
    if a.json or a.still:
        print(json.dumps(result, indent=2, allow_nan=False))
    else:
        display(result)
