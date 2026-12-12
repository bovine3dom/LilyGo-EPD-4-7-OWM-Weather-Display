# SPDX-License-Identifier: GPL-3.0-only
"""Test the freshness of channel residuals separately from numeric raw ranges."""
from collections import Counter, defaultdict
from itertools import combinations
from math import cos, dist, hypot, isfinite, radians, sin, sqrt
from statistics import median

from acquisition import STATES, SYSTEMS, channels
from raw_gnss import tick_delta


def eligible(packet):
    """Use one live, orbit-backed channel per satellite. prRes can still be stale."""
    return {sv: s for sv, s in channels(packet).items()
            if s['tracking'] & 1 and s['prediction_flags'] & 0xd0 == 0xc0
            and 0 < s['cn_dbhz'] <= 99 and isfinite(s['residual_m'])}


def sensitivity(a, b, tangent):
    """Absolute change in differential range per metre along a horizontal track."""
    def along(s):
        az, el = radians(s['azimuth_deg']), radians(s['elevation_deg'])
        return cos(el) * (sin(az)*tangent[0] + cos(az)*tangent[1])
    if not all(0 <= s['azimuth_deg'] <= 360 and 0 < s['elevation_deg'] <= 90 for s in (a, b)):
        return None
    return abs(along(a) - along(b))


def direction(plan, t):
    # A conditional design check only: local bearing at the scheduled location.
    a, b = plan.point(t-1), plan.point(t+1)
    if a is None or b is None:
        return None
    x = (b[0]-a[0])*cos(radians((a[1]+b[1])/2))
    y = b[1]-a[1]
    d = hypot(x, y)
    return (x/d, y/d) if d > 1e-6 else None


class ResidualAudit:
    """Compare pairs within one constellation. Keep the two receiver states distinct."""
    def __init__(self):
        self.by_state = defaultdict(Counter)
        self.slopes = defaultdict(list)

    def visit(self, epochs, plan=None, departure=0):
        # A new segment (boot, broken log or sleep) starts a new history.
        seen = {}
        last = reference = None
        for e in epochs:
            t = e.t - departure
            if plan is not None and not 0 <= t < plan.calls[-1][1]:
                continue
            if last:
                dt = e.t - last.t
                dr = tick_delta(e.tick, last.tick)/1000
                if last.window != e.window or dr < 0 or abs(dt-dr) > 5 or dt > 190:
                    seen.clear()
                    reference = None
            last = e
            sol = e.parts.get('sol')
            if not sol:
                continue
            state = sol['position_state']
            ref = sol['ecef_m']
            usable_ref = 5e6 < hypot(*ref) < 7e6
            # A fix, reset or new reference ends the comparison even if
            # this survey round observed the other constellation.
            if not usable_ref or sol['used'] or state not in (1, 3):
                seen.clear()
                reference = None
            elif reference is None or reference[0] != state or dist(reference[1], ref) >= .05:
                seen.clear()
                reference = state, ref
            for system in SYSTEMS:
                if system not in e.parts:
                    continue
                key = system + ':' + STATES[state]
                stats = self.by_state[key]
                stats['reports'] += 1
                sats = eligible(e.parts[system])
                stats['flagged_channels'] += len(sats)
                stats['used_channels'] += sum(s['prediction_flags'] & 1 for s in sats.values())
                stats['zero_residuals'] += sum(s['residual_m'] == 0 for s in sats.values())
                if len(sats) < 2:
                    continue
                stats['pair_epochs'] += 1
                stats['all_zero_epochs'] += all(s['residual_m'] == 0 for s in sats.values())
                if plan is not None and len(sats) == 2:
                    tangent = direction(plan, t)
                    if tangent:
                        gain = sensitivity(*sats.values(), tangent)
                        if gain is not None:
                            self.slopes[key].append(gain)
                if reference is None:
                    continue
                for i, j in combinations(sorted(sats), 2):
                    a, b = sats[i], sats[j]
                    pair = (system, i, j)
                    delta = a['residual_m'] - b['residual_m']
                    signal = a['cn_dbhz'], b['cn_dbhz']
                    prior = seen.get(pair)
                    seen[pair] = e, delta, signal
                    if not prior:
                        continue
                    prev, old, strength = prior
                    gap = tick_delta(e.tick, prev.tick)
                    if not 0 < gap <= 900000 or abs(gap/1000 - (e.t-prev.t)) > 5:
                        continue
                    stats['repeat_pairs'] += 1
                    stats['nonzero_repeats'] += abs(old) > .1
                    stats['signal_changed'] += signal != strength
                    stats['identical_difference'] += delta == old
                    stats['change_over_10cm'] += abs(delta-old) > .1

    def summary(self):
        out = {k: dict(v) for k, v in self.by_state.items()}
        for key, gains in self.slopes.items():
            # Equal, independent noise on two hypothetical pseudoranges.
            # Report a multiplier, never a position from the residual field.
            factors = [sqrt(2)/g for g in gains if g > 1e-6]
            out[key]['hypothetical_flat_track'] = dict(
                directions=len(gains), singular=len(gains)-len(factors),
                under_5x=sum(x <= 5 for x in factors),
                median_finite_noise_factor=round(median(factors), 2) if factors else None)
        return out
