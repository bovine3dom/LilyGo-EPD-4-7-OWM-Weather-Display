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
    start = end = None
    cuts = 0
    def seal(completed):
        nonlocal start, end
        if start is None:
            return
        elapsed = (end.ms - start.ms) & 0xffffffff
        sleep, gps = end.x_m - start.x_m, end.y_m - start.y_m
        measured = 0 <= sleep <= elapsed + 100 and 0 <= gps <= elapsed + 100 and sleep + gps <= elapsed + 100
        capacity = [r.measured_dmps for r in (start, end)]  # type 12 stores remaining mAh in this slot
        sessions.append(dict(complete=completed and start.flags == 1, elapsed_s=round(elapsed / 1000, 1),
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
        if r is None:
            seal(False); cuts += 1
            continue
        if start is not None and r.boot != start.boot:
            seal(False)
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
        if start is None:
            start = r; windows = useful = misses = 0; first = []
        end = r
        windows += r.flags == 2; useful += r.flags == 3; misses += r.flags == 4
        if r.flags in (3, 4) and r.course_deg >= 0:
            first.append(r.course_deg)
        if r.flags == 5:
            seal(True)
    seal(False)
    return dict(sessions=sessions, boot_sleeps=boot_sleeps, damaged_slots=cuts)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('capture', type=Path)
    print(json.dumps(report(p.parse_args().capture.read_bytes()), indent=2))
