#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare whole-badge battery current and SD activity. Output omits positions and timestamps."""
import argparse
from collections import defaultdict
import json
from pathlib import Path

from decode_flight import slots


VIEWS = ("Rail", "Overview", "Terrain", "Trip", "Trains", "History", "Confirm",
         "Menu", "Sources", "Power", "BatteryTest", "Endurance")


def totals(rows):
    if not rows:
        return {}
    elapsed = sum(r.date for r in rows)
    reads = sum(r.prior_chain_m for r in rows)
    writes = sum(r.y_m for r in rows)
    measured = [r for r in rows if r.course_deg != -32768]
    return {
        "windows": len(rows),
        "seconds": round(elapsed / 1000, 3),
        "mean_badge_mA": round(-sum(r.predicted_dmps * r.date for r in rows) / elapsed, 2),
        "gauge_drop_mAh": sum(r.course_deg for r in measured) if measured else None,
        "gauge_seconds": round(sum(r.date for r in measured) / 1000, 3),
        "atlas_sessions": sum(r.measured_chain_or_unused_m for r in rows),
        "atlas_ms": reads,
        "atlas_bytes": sum(r.age_ms for r in rows),
        "cache_hits": sum(r.station for r in rows),
        "log_sessions": sum(r.x_m for r in rows),
        "log_ms": writes,
        "verified_rows": sum(r.spread_m for r in rows),
        "write_fault_windows": sum(bool(r.flags & 4) for r in rows),
        "session_percent": round(100 * (reads + writes) / elapsed, 3),
        "panel_frames_s": round(1000 * sum(r.receiver_tod_ms for r in rows) / elapsed, 2),
        "base_draws": sum(r.delay_s for r in rows),
        "min_free_psram_KiB": min(r.run for r in rows),
        "min_largest_block_KiB": min(r.candidates for r in rows),
    }


def report(data):
    all_rows = []
    groups = defaultdict(list)
    damaged = unknown = 0
    for r in slots(data):
        if r is None:
            damaged += 1
            continue
        if r.kind != 14:
            continue
        if (r.systems != 1 or not 60000 <= r.date <= 71000 or r.view >= len(VIEWS)
                or min(r.x_m, r.y_m, r.measured_chain_or_unused_m, r.prior_chain_m) < 0
                or r.y_m + r.prior_chain_m > r.date or not -3000 <= r.predicted_dmps <= 0):
            unknown += 1
            continue
        all_rows.append(r)
        mode = "mixed" if r.flags & 2 else f"{VIEWS[r.view]} light={r.sigma_m} gps={r.flags & 1}"
        activity = "+".join(k for k, n in (("atlas", r.measured_chain_or_unused_m),
                                            ("log", r.x_m), ("write-error", r.flags & 4)) if n)
        groups[mode + " " + (activity or "quiet")].append(r)
    return {"damaged_slots": damaged, "unknown_windows": unknown, "all": totals(all_rows),
            "by_activity": {key: totals(rows) for key, rows in sorted(groups.items())}}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    print(json.dumps(report(parser.parse_args().capture.read_bytes()), indent=2))
