# SPDX-License-Identifier: GPL-3.0-only
"""Exclude private, half-open time ranges from train comparisons."""
from argparse import ArgumentTypeError
from datetime import datetime


def instant(value):
    try:
        dt = datetime.fromisoformat(value.removesuffix('Z') + ('+00:00' if value.endswith('Z') else ''))
        if dt.tzinfo is None or dt.microsecond:
            raise ValueError
        return int(dt.timestamp()) * 1000
    except ValueError:
        raise ArgumentTypeError('supply whole seconds and a UTC offset, e.g. 2026-01-02T10:00:00Z') from None


def parse_with_windows(parser):
    parser.add_argument('--exclude-utc', nargs=2, action='append', metavar=('START', 'END'),
                        type=instant, default=[], help='omit [START, END) from train analysis; repeat for each break')
    args = parser.parse_args()
    if any(start >= end for start, end in args.exclude_utc):
        parser.error('each exclusion must end after it starts')
    return args


def excluded(windows, ms):
    # A missing timestamp cannot establish that a measurement belongs to a train segment.
    return bool(windows) and (ms is None or any(start <= ms < end for start, end in windows))
