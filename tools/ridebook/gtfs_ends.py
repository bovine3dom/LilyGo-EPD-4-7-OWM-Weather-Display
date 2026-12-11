# SPDX-License-Identifier: GPL-3.0-only
"""Read the departure at the first stop and arrival at the last stop before clipping a trip."""
from clip import seconds


def observe(limits, trip, seq, stop, arrival, departure):
    row = limits.get(trip)
    if row is None:
        limits[trip] = [seq, stop, departure, seq, stop, arrival]
    else:
        if seq < row[0]: row[:3] = seq, stop, departure
        if seq > row[3]: row[3:] = seq, stop, arrival


def ends(row, names):
    if row is None: return [None, None]
    _, a, dep, _, b, arr = row
    return [[names[stop], seconds(clock)] if names.get(stop) and clock else None
            for stop, clock in ((a, dep), (b, arr))]
