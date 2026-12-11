#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Watch the native USB path in the foreground. Leave the serial port with its owner."""
import argparse
from datetime import datetime, timezone
from pathlib import Path
import stat
import time


def watch(port, seconds):
    end = time.monotonic() + seconds
    previous = None
    while time.monotonic() < end:
        try:
            present = stat.S_ISCHR(port.stat().st_mode)
        except FileNotFoundError:
            present = False
        if present != previous:
            stamp = datetime.now(timezone.utc).isoformat(timespec="milliseconds")
            print(stamp, "USB present" if present else "USB absent",
                  "(watcher waiting)" if previous is None else "", flush=True)
            previous = present
        time.sleep(0.1)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", type=Path)
    parser.add_argument("--seconds", type=int, default=1800)
    args = parser.parse_args()
    watch(args.port, max(1, args.seconds))
