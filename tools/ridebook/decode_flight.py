#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Decode an offline ride log read from offset 0x891000. Coordinates and times are private."""
import argparse
import csv
import struct
import sys
import zlib
from pathlib import Path

ROW = struct.Struct('<7I4iI5h3H6b6BI')
FIELDS = ('tag boot ms utc receiver_tod_ms date station x_m y_m measured_chain_or_unused_m prior_chain_m '
          'age_ms measured_dmps scheduled_dmps predicted_dmps course_deg delay_s run candidates spread_m '
          'line quality signals good_signals sats_used fourth_cn kind flags sigma_m systems listed view crc').split()


def records(data):
    if len(data) % ROW.size:
        raise ValueError('incomplete read: request an exact multiple of 80 bytes')
    for i in range(0, len(data), ROW.size):
        raw = data[i:i+ROW.size]
        if raw == b'\xff' * ROW.size:
            break
        row = ROW.unpack(raw)
        if row[0] != 0x31474c52 or row[-1] != zlib.crc32(raw[:-4]):
            print(f'Skipped damaged record {i//ROW.size}', file=sys.stderr)
            continue
        yield row


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    args = parser.parse_args()
    writer = csv.writer(sys.stdout)
    writer.writerow(FIELDS)
    writer.writerows(records(args.capture.read_bytes()))
