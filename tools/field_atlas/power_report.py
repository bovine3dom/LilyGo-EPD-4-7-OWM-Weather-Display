#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Summarize one complete H752 battery trace; accept the serial stream on standard input."""
from collections import defaultdict, namedtuple
from dataclasses import dataclass
import argparse
import re
import sys

Row = namedtuple("Row", "ms frames paints clears bases draw_ms mv ma avg remaining usb gps fix light panel view event bench")
VIEWS = ("zoom", "overview", "terrain", "trip", "trains", "history", "reset", "menu", "sources", "power", "battery-test", "walensee-demo")


def last_trace(lines):
    last = pending = None
    for line in lines:
        if "PWR1 " not in line:
            continue
        value = line.split("PWR1 ", 1)[1].strip()
        head = re.fullmatch(r"begin boot=([0-9a-f]{8}) count=(\d+)", value)
        if head:
            pending = (head[1], int(head[2]), [])
        elif pending and value == "end":
            if len(pending[2]) == pending[1]:
                last = (pending[0], pending[2])
            pending = None
        elif pending:
            try:
                pending[2].append(Row(*map(int, value.split(","))))
            except (TypeError, ValueError):
                pending = None
    return last


@dataclass
class Use:
    seconds: float = 0
    mws: float = 0
    count: int = 0
    frames: int = 0
    paints: int = 0
    clears: int = 0
    bases: int = 0
    draw_ms: int = 0

    def add(self, seconds, mw):
        self.seconds += seconds
        self.mws += seconds * mw
        self.count += 1

    def mean(self):
        return self.mws / self.seconds


def report(rows):
    groups, bench, skipped, sleeps = defaultdict(Use), defaultdict(Use), defaultdict(int), []
    since = rows[0].ms if rows else 0
    for a, b in zip(rows, rows[1:]):
        dt = (b.ms - a.ms) & 0xffffffff
        if a.bench != b.bench:
            since = b.ms
        if a.event == 1 and b.event == 2:
            if a.usb == b.usb == 0 and dt >= 600000 and 0 <= b.remaining <= a.remaining - 2:
                sleeps.append((dt / 1000, (a.remaining - b.remaining) * 3600000 / dt))
            skipped["sleep"] += 1
            continue
        if a.usb != 0 or b.usb != 0:
            skipped["USB or unknown source"] += 1
            continue
        if (not 0 < dt <= 8000 or a.event or b.event or min(a.mv, b.mv) < 2500 or max(a.mv, b.mv) > 4500
                or min(a.ma, b.ma) == -32768 or max(a.ma, b.ma) > 0):
            skipped["transition or missing reading"] += 1
            continue
        if (a.gps, a.light, a.view, a.bench) != (b.gps, b.light, b.view, b.bench):
            skipped["mixed settings"] += 1
            continue
        action = ("clear" if b.clears != a.clears else "base" if b.bases != a.bases else
                  "paint" if a.frames != b.frames or a.paints != b.paints else "still")
        key = (b.gps, b.fix, b.light, VIEWS[b.view] if 0 <= b.view < len(VIEWS) else "?", action)
        mw = -(a.ma * a.mv + b.ma * b.mv) / 2000
        g = groups[key]
        g.add(dt / 1000, mw)
        for counter in ("frames", "paints", "clears", "bases", "draw_ms"):
            delta = (getattr(b, counter) - getattr(a, counter)) & 0xffffffff
            setattr(g, counter, getattr(g, counter) + delta)
        if (b.bench in (2, 3, 4) and ((a.ms-since) & 0xffffffff) >= 20000 and action == "still"
                and b.view == 7 and b.gps == int(b.bench != 3)):
            bench[(b.light, b.bench)].add(dt / 1000, mw)
    return groups, bench, skipped, sleeps


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", nargs="?", type=argparse.FileType("r"), default=sys.stdin)
    args = parser.parse_args()
    trace = last_trace(args.file)
    if trace is None:
        parser.exit(2, "Send b to the badge. Supply a complete PWR1 dump.\n")
    boot, rows = trace
    groups, bench, skipped, sleeps = report(rows)
    print(f"Boot {boot}; {len(rows)} samples. Battery discharge only.")
    print("GPS  fix  light  view      activity  seconds  mean_mW  energy_mWh   frames paints clears bases draw_ms")
    for (gps, fix, light, view, action), g in sorted(groups.items()):
        print(f"{gps:3} {fix:4} {light:6}  {view:<8}  {action:<8} {g.seconds:7.1f} {g.mean():8.1f} {g.mws/3600:11.3f}"
              f" {g.frames:8} {g.paints:6} {g.clears:6} {g.bases:5} {g.draw_ms:7}")
    seconds = sum(g.seconds for g in groups.values())
    if seconds:
        total = sum(g.mws for g in groups.values())
        print(f"Usable battery intervals: {seconds:.1f} s, {total/seconds:.1f} mW mean, {total/3600:.3f} mWh.")
    for k in sorted({k for k, _ in bench}):
        all_three = [bench[(k, p)] for p in (2, 3, 4)]
        if min(g.seconds for g in all_three) >= 30:
            a, b, c = [g.mean() for g in all_three]
            print(f"GPS + radio supply A/B/A at light {k}: {a:.1f} / {b:.1f} / {c:.1f} mW; estimated increment {(a+c)/2-b:.1f} mW.")
    for seconds, ma in sleeps:
        print(f"Sleep window {seconds:.0f} s: about {ma:.1f} mA if on battery throughout (capacity difference).")
    print("Skipped intervals:", dict(skipped))


if __name__ == "__main__":
    main()
