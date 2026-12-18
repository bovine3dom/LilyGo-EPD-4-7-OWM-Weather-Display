#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Measure delay changes. Only the British paired event reports measure dwell."""
import argparse
from collections import Counter, defaultdict
from datetime import date
from pathlib import Path


def minute(value):
    h, m = map(int, value.split(':')[:2])
    if not (0 <= h < 24 and 0 <= m < 60):
        raise ValueError(value)
    return 60*h + m


def delta(t, reference):
    return (t - reference + 720) % 1440 - 720


def update(states, train, day, first, last):
    if train.get('ssd') != day or not train.get('rid'):
        return
    locations = train.get('Location', [])
    for loc in locations if isinstance(locations, list) else [locations]:
        if not (loc.get('pta') and loc.get('ptd') and loc.get('tpl')):
            continue
        dep = minute(loc['ptd'])
        if not first <= dep < last:
            continue
        # Keep distinct visits to the same station. Later updates can
        # contain only one side of the stop or withdraw an earlier actual.
        key = train['rid'], loc['tpl'], minute(loc['pta']), dep
        pair = states.setdefault(key, [None, None])
        for i, field in enumerate(('arr', 'dep')):
            event = loc.get(field)
            if not isinstance(event, dict):
                continue
            if event.get('atRemoved') in (True, 'true'):
                pair[i] = None
            elif event.get('at'):
                pair[i] = minute(event['at'])


def observations(states):
    counts = Counter()
    for (_, _, sa, sd), (a, d) in states.items():
        if a is None or d is None:
            counts['unpaired'] += 1
            continue
        dwell, planned = delta(d, a), delta(sd, sa)
        if dwell < 0 or planned < 0:
            counts['reversed'] += 1
            continue
        counts['paired'] += 1
        yield delta(a, sa), delta(d, sd), dwell, planned
    print('Public calls:', dict(counts))


def darwin(root, day):
    import io
    import orjson
    import zstandard
    states = {}
    malformed = 0
    # Archive names give the end hour. Use the UTC winter sample with
    # margins before and after the scheduled public departure window.
    paths = sorted(root.glob(f'{day}T*.jsonl.zst'))
    for hour in range(9, 20):
        files = [p for p in paths if int(p.name[11:13]) == hour]
        if not files:
            raise ValueError(f'Missing archive for {day} hour {hour}')
        for path in files:
            with path.open('rb') as src, zstandard.ZstdDecompressor(max_window_size=2**28).stream_reader(src) as stream:
                for line in io.BufferedReader(stream):
                    if b'\\"at\\"' not in line and b'\\"atRemoved\\"' not in line:
                        continue
                    try:
                        payload = orjson.loads(line)['data']['bytes']
                        train = orjson.loads(payload).get('uR', {}).get('TS', {})
                    except orjson.JSONDecodeError:
                        malformed += 1
                        continue
                    for entry in train if isinstance(train, list) else [train]:
                        update(states, entry, day, 11*60, 16*60)
    print('Malformed event records:', malformed)
    return list(observations(states))


def rfi(hive):
    # The on_voie_tous RFI training export omits the label snapshot.
    # Compare one last visible estimate per departure, near the predicted
    # departure. Require a consistent service identity across stations.
    import duckdb
    import pyarrow as pa
    pa.set_cpu_count(1)
    pa.set_io_thread_count(1)
    db = duckdb.connect(config={'threads': 1, 'memory_limit': '512MB'})
    db.execute('create table reports(service_day varchar, station varchar, train varchar, '
               'carrier varchar, destination varchar, planned bigint, observed bigint, delay int)')
    for p in sorted(hive.glob('station=*/part0.arrow')):
        with pa.memory_map(str(p), 'r') as src:
            table = pa.ipc.open_file(src).read_all()
            db.register('snapshots', table)
            db.execute('''insert into reports select serviceDate, station, trainNumber, carrier,
                       predictedDestination, scheduledTime, timestamp, delayMinutes from snapshots
                       qualify row_number() over (partition by departureId order by timestamp desc) = 1''')
            db.unregister('snapshots')
    rows = db.execute('''with good as (
        select *, count(*) over (partition by service_day, train, carrier, destination, planned) as multiplicity
        from reports where train != '' and destination != '' and carrier != '' and delay >= 0
        and planned + delay*60 - observed between -300 and 600), pairs as (
        select *, lag(delay) over w as prior, lag(planned) over w as origin, lag(station) over w as prev,
            lag(observed) over w as earlier, lag(multiplicity) over w as previous_count
        from good window w as (partition by service_day, train, carrier, destination order by planned))
        select prior, delay from pairs where multiplicity=1 and previous_count=1 and station != prev
        and planned-origin between 300 and 3600 and observed>earlier''').fetchall()
    print('RFI board pairs:', len(rows))
    return rows


def residual(rows, elapsed, horizon):
    # A random observation of a stopped train samples the long stops
    # more often. Count minutes when both ends of a span fit inside a
    # recorded stop. Use the same planned dwell for each comparison.
    groups = defaultdict(Counter)
    for a, _, dwell, planned in rows:
        if planned != 2 or a < 0:
            continue
        label = '0-4' if a < 5 else '5-14' if a < 15 else '15+'
        c = groups[label]
        c['calls'] += 1
        c['sample'] += max(0, dwell - elapsed)
        c['still'] += max(0, dwell - elapsed - horizon)
    return groups


def summary(rows, actual):
    # Durations and reports have minute precision. Keep the two sources
    # separate: a board revision also includes the intervening run.
    groups = defaultdict(list)
    for a, d, *_ in rows:
        label = '<5' if a < 5 else '5-14' if a < 15 else '15-29' if a < 30 else '30+'
        extra = d-max(0, a)
        groups[label].append(extra)
        groups['all'].append(extra)
        if actual and a >= 15:
            groups['15+'].append(extra)
    print('incoming count negative unchanged extra>=1 >=2 >=3 >=5 >=10 >=15')
    for label, values in sorted(groups.items()):
        print(label, len(values), sum(x < 0 for x in values), sum(x == 0 for x in values),
              *(sum(x >= limit for x in values) for limit in (1, 2, 3, 5, 10, 15)))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', choices=['darwin', 'rfi'])
    parser.add_argument('root', type=Path)
    parser.add_argument('--day', type=date.fromisoformat)
    args = parser.parse_args()
    if args.source == 'darwin':
        if not args.day or args.day.month not in (11, 12, 1, 2):
            parser.error('Supply a UK winter date with --day')
        data = darwin(args.root, str(args.day))
        summary(data, True)
        print('Two-minute calls: incoming elapsed horizon calls sample_minutes still_minutes')
        for elapsed in (0, 2):
            for horizon in (2, 5, 10):
                for band, c in sorted(residual(data, elapsed, horizon).items()):
                    print(band, elapsed, horizon, c['calls'], c['sample'], c['still'])
    else:
        summary(rfi(args.root), False)
