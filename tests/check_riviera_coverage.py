#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Cross-check direct Genova–Ventimiglia trains in the field and the card timetables."""
import argparse
from datetime import datetime, timedelta, timezone
import json
from pathlib import Path
import subprocess
import sys
from zoneinfo import ZoneInfo

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT/'tools/ridebook'), str(ROOT/'tools/field_atlas')]
from picker_ends import field_tables


def through():
    # The independent dated GTFS check verifies this field table against the publisher.
    table = next(t for t in field_tables(ROOT/'firmware/atlas_pro/travel.bin') if t.title == 'Ponente')
    day = table.dates.index(20261213)
    zero = datetime(2026, 12, 13, tzinfo=ZoneInfo('Europe/Rome')).astimezone(timezone.utc)
    def utc(t):
        return (zero + timedelta(seconds=t)).strftime('%Y-%m-%dT%H:%M:%SZ')
    # Resolve both stations by a terminating service so a shorter or longer train can also match.
    def endpoint(name, at):
        ids = {run.seq[at][0] for run in table.runs if run.local[at] == name}
        assert len(ids) == 1
        return ids.pop()
    start, end = endpoint(b'Genova Piazza Principe', 0), endpoint(b'Ventimiglia', -1)
    for run in table.runs:
        if not (run.mask & (1 << day)):
            continue
        dep = None
        for site, a, d, flags in run.seq:
            if flags & 2:
                continue
            if site == start:
                dep = d
            if site == end and dep is not None:
                yield run.label, utc(dep), utc(a)
                break


def audit(reader, cards):
    routes = sorted(through())
    assert len(routes) == 14
    covered = set()
    for path in cards:
        with path.open('rb') as f:
            edition = f.read(40)[8:40].hex()
        missing, different = [], []
        for label, dep, arr in routes:
            cmd = [reader, path, edition, '450', '300', '900',
                   '44.4162', '8.9209', dep, 'dep', '43.7925', '7.6096', arr, 'arr', '--all']
            result = json.loads(subprocess.check_output(cmd))
            matches = [r for r in result['candidates'] if r['label'] == label]
            if not matches:
                missing.append(label)
            elif any(r['score'] == 0 and not r['delta_s'] and r['arrival_utc'] == arr for r in matches):
                covered.add((label, dep, arr))
            else:
                different.append(label)
        print(path.name, 'missing:', missing, 'time differences:', different)
    if covered != set(routes):
        raise SystemExit(f'Check {sorted(set(routes) - covered)}')
    print(f'All {len(routes)} Sunday services have a matching train number and endpoint times.')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('reader', type=Path)
    p.add_argument('cards', type=Path, nargs='+')
    a = p.parse_args()
    audit(a.reader, a.cards)
