#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Summarise measured endurance sessions from a private card or flash ride export."""
import argparse
import json
from pathlib import Path
from statistics import median
from decode_flight import slots


def report(data):
    sessions, boot_sleeps = [], []
    start = end = pending = None
    cuts = 0
    def seal(completed):
        nonlocal start, end
        if start is None:
            return
        elapsed = (end.ms - start.ms) & 0xffffffff
        sleep, gps = end.x_m - start.x_m, end.y_m - start.y_m
        # A powered GPS can keep acquiring during a CPU nap. Older logs
        # have no overlap counter, so validate the two clocks independently.
        measured = 0 <= sleep <= elapsed + 100 and 0 <= gps <= elapsed + 100
        stats = {}
        if initial and final:
            overlap = final.receiver_tod_ms - initial.receiver_tod_ms
            count = final.x_m - initial.x_m
            if measured and 0 <= overlap <= min(sleep, gps) + 100:
                stats.update(powered_sleep_s=round(overlap / 1000, 3),
                             quiet_sleep_s=round((sleep - overlap) / 1000, 3))
            if count > 0:
                stats.update(quiet_samples=count, quiet_mean_mA=round((final.y_m - initial.y_m) / count, 2))
                if initial.x_m == 0:
                    stats.update(quiet_min_mA=final.measured_chain_or_unused_m, quiet_max_mA=final.prior_chain_m)
            stats.update(snapshots=final.station - initial.station, draw_s=round((final.age_ms - initial.age_ms) / 1000, 3))
            if initial.listed == final.listed == 254:
                stats.update(hot_starts=final.candidates - initial.candidates, hot_fallbacks=fallbacks,
                             median_hot_first_fix_s=median(hot_first) if hot_first else None,
                             median_ordinary_first_fix_s=median(ordinary_first) if ordinary_first else None)
        if first_battery and last_battery:
            span = (last_battery.ms - first_battery.ms) & 0xffffffff
            drop = first_battery.measured_dmps - last_battery.measured_dmps
            if span:
                stats.update(battery_s=round(span / 1000, 1), battery_mAh=drop,
                             mean_battery_mA=round(drop * 3600000 / span, 2))
        capacity = [r.measured_dmps for r in (start, end)]  # type 12 stores remaining mAh in this slot
        sessions.append(dict(**stats, complete=completed and start.flags == 1, elapsed_s=round(elapsed / 1000, 1),
                             asleep_s=round(sleep / 1000, 1) if measured else None,
                             receiver_on_s=round(gps / 1000, 1) if measured else None,
                             asleep_pct=round(100 * sleep / elapsed, 2) if measured and elapsed >= sleep and elapsed else None,
                             receiver_off_pct=round(100 * (elapsed - gps) / elapsed, 2) if measured and elapsed >= gps and elapsed else None,
                             naps=end.station - start.station, windows=windows, useful=useful, timeouts=misses,
                             nap_failures=end.predicted_dmps-start.predicted_dmps
                             if 0 <= start.predicted_dmps <= end.predicted_dmps else None,
                             other_wakes=end.delay_s-start.delay_s
                             if 0 <= start.delay_s <= end.delay_s and start.predicted_dmps >= 0 else None,
                             median_first_fix_s=median(first) if first else None,
                             gauge_drop_mAh=capacity[0] - capacity[1] if start.systems == end.systems == 0 and all(0 <= n < 32767 for n in capacity) else None))
        start = end = None
    windows = useful = misses = 0
    first = []
    for r in slots(data):
        totals, pending = pending, None
        if r is None:
            seal(False); cuts += 1
            continue
        if start is not None and r.boot != start.boot:
            seal(False)
        if r.kind == 21:
            pending = r
            continue
        if r.kind == 13:
            pins = r.y_m
            boot_sleeps.append(dict(gap_s=round(r.age_ms / 1000, 2), wake_cause=r.flags,
                                    before_restore_mA=None if r.x_m == -(1 << 31) else r.x_m,
                                    gps_enable=bool(pins & 1) if pins >= 0 else None,
                                    panel_good=bool(pins & 0x4000) if pins >= 0 else None,
                                    remaining_mAh=r.measured_dmps if r.measured_dmps >= 0 else None))
        if r.kind != 12 or not 1 <= r.flags <= 5:
            continue
        if r.flags == 1 or (end is not None and (r.x_m < end.x_m or r.y_m < end.y_m or r.station < end.station)):
            seal(False)
        if totals and (totals.boot, totals.ms, totals.flags) != (r.boot, r.ms, r.flags):
            totals = None
        if start is None:
            start = r; windows = useful = misses = 0; first = []
            hot_first, ordinary_first, fallbacks = [], [], 0
            initial = totals
            first_battery = last_battery = None
        end, final = r, totals
        if r.systems == 0 and 0 <= r.measured_dmps < 32767:
            first_battery = first_battery or r
            last_battery = r
        windows += r.flags == 2; useful += r.flags == 3; misses += r.flags == 4
        if r.flags in (3, 4):
            if r.course_deg >= 0:
                first.append(r.course_deg)
            # A useful phone reply can end a window before the first local fix.
            if totals and totals.listed == 254 and totals.quality in (0, 1, 2):
                fallbacks += totals.quality == 2
                if r.course_deg >= 0:
                    (hot_first if totals.quality else ordinary_first).append(r.course_deg)
        if r.flags == 5:
            seal(True)
    seal(False)
    return dict(sessions=sessions, boot_sleeps=boot_sleeps, damaged_slots=cuts)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('capture', type=Path)
    print(json.dumps(report(p.parse_args().capture.read_bytes()), indent=2))
