#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Inspect GPS broadcasts on the badge. Report subframes seen and actual live orbit counts."""
import argparse
from base64 import b64encode
from collections import defaultdict
import json
from pathlib import Path

from decode_flight import ROW, slots
from phone_gnss import badge_sessions
from phone_lnav import unpack


def navigation(row):
    """Recover the Android navigation fields for the existing LNAV decoder."""
    return dict(messageType=0x101, sv=row.listed, subId=row.sigma_m, status=row.systems,
                data=b64encode(ROW.pack(*row)[20:60]).decode('ascii'))


def report(rows):
    parts = defaultdict(set)
    decoded = set()
    count = invalid = windows = received = ready = pairs = used = 0
    for row in rows:
        if row is None:
            continue
        if row.kind == 19 and row.flags & 32:
            windows += 1
            received += row.measured_dmps
            ready = max(ready, row.scheduled_dmps)
            pairs += row.course_deg
            used += row.delay_s
        if row.kind != 20:
            continue
        count += 1
        data = unpack(navigation(row))
        if data is None:
            invalid += 1
            continue
        sub, issue, _ = data
        key = row.listed, issue
        parts[key].add(sub)
        if row.flags & 1:
            decoded.add(key)
    # Receipt across a whole recording does not imply simultaneous validity.
    return dict(windows=windows, reported_subframes=received if windows else None,
                saved_subframes=count, invalid_subframes=invalid,
                peak_usable_orbits=ready if windows else None, matched_epochs=pairs if windows else None,
                applied_epochs=used if windows else None,
                broadcasts=[dict(gps=f'G{sv:02}', issue=issue, seen=sorted(parts[sv, issue]),
                                 decoded_on_badge=(sv, issue) in decoded)
                            for sv, issue in sorted(parts)])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('ride', type=Path, help='one private .ride file or FIELDLOG session folder')
    args = parser.parse_args()
    print(json.dumps(report(slots(badge_sessions([args.ride]))), indent=2))
