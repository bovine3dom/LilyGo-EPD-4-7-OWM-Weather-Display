#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Decode an offline ride log read from offset 0x891000. Coordinates and times are private."""
import argparse
import csv
from collections import namedtuple
import struct
import sys
import zlib
from pathlib import Path

ROW = struct.Struct('<7I4iI5h3H6b6BI')
FIELDS = ('tag boot ms utc receiver_tod_ms date station x_m y_m measured_chain_or_unused_m prior_chain_m '
          'age_ms measured_dmps scheduled_dmps predicted_dmps course_deg delay_s run candidates spread_m '
          'line quality signals good_signals sats_used fourth_cn kind flags sigma_m systems listed view crc').split()


Reading = namedtuple('Reading', FIELDS)


def motion_quality(row):
    """Return speed (m/s) and bearing (degrees) 68% half-widths for a phone fix."""
    codes = -1 - row.measured_chain_or_unused_m
    if row.kind != 1 or row.flags & 68 != 68 or not 1 <= codes <= 65535:
        return None, None
    return tuple((v-1)**2/256 if v else None for v in (codes & 255, codes >> 8))


def slots(data):
    """Keep a damaged slot as a boundary for time-series analysis."""
    if len(data) % ROW.size:
        raise ValueError('incomplete read: request an exact multiple of 80 bytes')
    for i in range(0, len(data), ROW.size):
        raw = data[i:i+ROW.size]
        if raw == b'\xff' * ROW.size:
            break
        row = Reading._make(ROW.unpack(raw))
        yield row if row.tag == 0x31474c52 and row.crc == zlib.crc32(raw[:-4]) else None


def records(data):
    for i, row in enumerate(slots(data)):
        if row is None:
            print(f'Skipped damaged record {i}', file=sys.stderr)
        else:
            yield row


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    args = parser.parse_args()
    writer = csv.writer(sys.stdout)
    writer.writerow(FIELDS)
    writer.writerows(records(args.capture.read_bytes()))
