#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build a local-clock station pack from successive original editions of one rail publisher."""
import argparse
import calendar
from collections import Counter, defaultdict
import csv
from datetime import date, datetime, time, timedelta
import hashlib
import io
import json
from math import cos, radians
from pathlib import Path
import struct
from zipfile import ZipFile
from zoneinfo import ZoneInfo

from nearby_extract import box_e5, expand, inside, label
from nearby_pack import EPOCH, WEEK, gtdate, utcday, write_tables
from planet_links import PASSENGER, seconds

DAY = timedelta(days=1)
CLOCK = struct.Struct('<iiHH64s12i')
CHANGE = struct.Struct('<Hh')            # days from first clock entry, minutes east of UTC at local noon
POLICY = 1                               # last complete month; three dates and 75% of each weekday
MAX_CHANGES = 256


def table(z, name):
    with z.open(name + '.txt') as raw, io.TextIOWrapper(raw, encoding='utf-8-sig', newline='') as f:
        yield from csv.DictReader(f)


def sha(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def rail_calendar_window(z, routes, first, last):
    """Scope a mixed-mode source to the union envelope of published rail rules, including removal dates."""
    skip={r['trip_id'] for r in table(z,'frequencies')} if 'frequencies.txt' in z.namelist() else set()
    ids={t['service_id'] for t in table(z,'trips') if t['route_id'] in routes and t['trip_id'] not in skip}
    begin=end=None
    def add(a,b):
        nonlocal begin,end
        a,b=max(a,first),min(b,last)
        if a<=b:begin=min(begin,a) if begin else a;end=max(end,b) if end else b
    if 'calendar.txt' in z.namelist():
        for r in table(z,'calendar'):
            if r['service_id'] in ids and any(r[w]=='1' for w in WEEK):add(gtdate(r['start_date']),gtdate(r['end_date']))
    if 'calendar_dates.txt' in z.namelist():
        for r in table(z,'calendar_dates'):
            if r['service_id'] in ids:
                if r['exception_type'] not in ('1','2'):raise ValueError('Unknown service exception')
                d=gtdate(r['date']);add(d,d)
    if begin is None:raise ValueError('No published passenger rail dates in the source interval')
    return begin,end

def feed(path, rail_window=False):
    with ZipFile(path) as z:
        if 'busone_calendar.json' in z.namelist() and json.loads(z.read('busone_calendar.json'))['calendar']['provisional']:
            raise ValueError('Use the published calendar before a provisional extension')
        infos = list(table(z, 'feed_info'))
        if len(infos) != 1:
            raise ValueError('Supply one source with a declared coverage interval')
        info = infos[0]
        start, end = (gtdate(info[k]) for k in ('feed_start_date', 'feed_end_date'))
        if end < start or not info.get('feed_publisher_url'):
            raise ValueError('Source coverage or publisher is missing')
        agency = {a.get('agency_id', ''): a['agency_timezone'] for a in table(z, 'agency')}
        rail = [r for r in table(z, 'routes') if int(r['route_type']) in PASSENGER]
        zones = {agency[agency_key(r, agency)] for r in rail}
        if len(zones) != 1 or next(iter(zones)) in ('UTC', 'Etc/UTC', 'GMT'):
            raise ValueError('Supply original rail routes using one named civil service clock')
        scope={}
        if rail_window:
            scope=dict(declared_first=start.isoformat(),declared_last=end.isoformat(),scope='passenger-rail-calendar-rules-and-exceptions')
            start,end=rail_calendar_window(z,{r['route_id'] for r in rail},start,end)
    return dict(**scope,publisher=info['feed_publisher_url'], version=info.get('feed_version', ''),
                sha256=sha(path), first=start.isoformat(), last=end.isoformat(), zone=zones.pop())


def agency_key(r, agencies):
    return r.get('agency_id', '') or (next(iter(agencies)) if len(agencies) == 1 else '')


def interval(a, b, first, n):
    lo, hi = max(0, utcday(a)-first), min(n, utcday(b)-first+1)
    return ((1 << hi) - (1 << lo)) if hi > lo else 0


def epoch_masks(editions):
    starts = [date.fromisoformat(e['first']) for e in editions]
    ends = [date.fromisoformat(e['last']) for e in editions]
    if starts != sorted(starts) or len({e['sha256'] for e in editions}) != len(editions):
        raise ValueError('Supply distinct publisher editions in chronological order')
    if len({(e['publisher'], e['zone']) for e in editions}) != 1:
        raise ValueError('Use one publisher and service clock per pack')
    start, end = starts[0], ends[-1]
    n = (end-start).days+1
    if not 1 <= n <= 2048:
        raise ValueError('Use an archive window of 1 to 2048 days')
    claimed = 0
    effective = [0]*len(editions)
    for i in range(len(editions)):
        # After a replacement starts, even a longer tail in the superseded edition has expired.
        until = min(ends[i], starts[i+1]-DAY) if i+1 < len(editions) else ends[i]
        window = interval(starts[i], until, utcday(start), n)
        effective[i] = window
        claimed |= window
    if claimed.bit_count() != n:
        raise ValueError('A source edition must cover each date in the archive window')
    return start, end, effective


def weekdays(start, n):
    out = [0]*7
    for i in range(n):
        out[(start.weekday()+i) % 7] |= 1 << i
    return out


def service_masks(z, ids, start, end, ownership):
    result = dict.fromkeys(ids, 0)
    n = (end-start).days + 1
    week = weekdays(start, n)
    first = utcday(start)
    if 'calendar.txt' in z.namelist():
        seen = set()
        for r in table(z, 'calendar'):
            service = r['service_id']
            if service not in result:
                continue
            if service in seen or any(r[k] not in ('0','1') for k in WEEK):
                raise ValueError('Invalid base calendar')
            seen.add(service)
            days = sum(week[i] for i,k in enumerate(WEEK) if r[k] == '1')
            result[service] = days & interval(gtdate(r['start_date']), gtdate(r['end_date']), first, n)
    if 'calendar_dates.txt' in z.namelist():
        for r in table(z, 'calendar_dates'):
            service = r['service_id']
            if service not in result:
                continue
            i = utcday(gtdate(r['date']))-first
            if not 0 <= i < n:
                continue
            if r['exception_type'] == '1':
                result[service] |= 1 << i
            elif r['exception_type'] == '2':
                result[service] &= ~(1 << i)
            else:
                raise ValueError('Unknown service exception')
    elif 'calendar.txt' not in z.namelist():
        raise ValueError('Missing published calendar')
    return {s: m & ownership for s,m in result.items()}


def reference_months(start, end):
    """Use exactly one full month of evidence for each target month, including closed days."""
    ref = [-1]*12
    d = start.replace(day=1)
    while d <= end:
        next_month = d + DAY*calendar.monthrange(d.year, d.month)[1]
        if start <= d and next_month-DAY <= end:
            ref[d.month-1] = utcday(d)
        d = next_month
    opportunities = []
    for first in ref:
        for w in range(7):
            if first < 0:
                opportunities.append(0)
                continue
            d = EPOCH + DAY*first
            days = calendar.monthrange(d.year, d.month)[1]
            opportunities.append(sum(1 << (first-utcday(start)+i) for i in range((w-d.weekday())%7, days, 7)))
    return ref, opportunities


def signature_mask(mask, opportunities):
    profile = 0
    for i, group in enumerate(opportunities):
        yes = (mask & group).bit_count()
        if yes >= 3 and yes*4 >= 3*group.bit_count():
            profile |= 1 << i
    return profile


def clock_header(zone, start, end, horizon, refs):
    first, last = start - 16*DAY, horizon + DAY
    if horizon <= end or utcday(first)<0 or utcday(last)>100000 or (last-first).days > 65535:
        raise ValueError('Choose a supported future date for the service clock')
    name = zone.encode('ascii')
    if len(name) >= 64:
        raise ValueError('Clock name exceeds card format')
    tz = ZoneInfo(zone)
    changes = []
    for i in range((last-first).days+1):
        offset = int(datetime.combine(first+i*DAY, time(12), tz).utcoffset().total_seconds())
        if offset % 60 or abs(offset) > 14*3600:
            raise ValueError('Use a modern service clock with whole-minute offsets')
        minutes = offset//60
        if not changes or changes[-1][1] != minutes:
            if changes and abs(minutes-changes[-1][1]) >= 1440:
                raise ValueError('Civil date discontinuity in this zone')
            changes.append((i, minutes))
    if len(changes) > MAX_CHANGES:
        raise ValueError('Shorten the clock horizon')
    header = CLOCK.pack(utcday(first), utcday(last), len(changes), POLICY, name, *refs)
    return header + b''.join(CHANGE.pack(*c) for c in changes), len(changes)


def coord(row):
    try:
        lat,lon = (round(float(row[k])*100000) for k in ('stop_lat', 'stop_lon'))
    except (ValueError,TypeError,KeyError):
        return None
    if -9000000<=lat<=9000000 and -18000000<=lon<=18000000:
        return lat,lon
    return None


def add_lane(lanes, mask):
    # Lane j runs on dates with at least j+1 simultaneous source trips of this exact signature.
    for i, existing in enumerate(lanes):
        if not mask:
            return
        lanes[i] |= mask
        mask &= existing
    if mask:
        lanes.append(mask)


def station_version(raw, anchor, versions, counts):
    variants = versions[raw]
    lat,lon = anchor
    def distance(v):
        y,x = v
        return (1.1132*(lat-y))**2 + (1.1132*cos(radians(lat/100000))*(lon-x))**2
    if variants:
        i = min(range(len(variants)), key=lambda k: distance(variants[k]))
        if distance(variants[i]) <= 1500**2:
            return raw,i
        counts['moved_station_ids'] += 1
    variants.append(anchor)
    return raw,len(variants)-1


def collect(path, outer, start, end, ownership, patterns, places, versions, counts, mixed=False):
    with ZipFile(path) as z:
        rows = {r['stop_id']:r for r in table(z, 'stops')}
        platform = {}
        near = set()
        for key,r in rows.items():
            if r.get('location_type', '') not in ('','0'):
                continue
            parent = r.get('parent_station') or key
            if parent not in rows:
                raise ValueError(f'Missing parent {parent}')
            centre, point = coord(rows[parent]), coord(r)
            if not (centre or point):
                continue
            platform[key] = (parent, centre or point, point or centre)
            if any(inside(outer,*p) for p in (centre,point) if p):
                near.add(parent)
        agencies = {r.get('agency_id','') for r in table(z,'agency')}
        routes = {r['route_id']:r for r in table(z, 'routes') if int(r['route_type']) in PASSENGER}
        freq = {r['trip_id'] for r in table(z,'frequencies')} if 'frequencies.txt' in z.namelist() else set()
        trips = {t['trip_id']:t for t in table(z,'trips') if t['route_id'] in routes}
        selected = set()
        for c in table(z, 'stop_times'):
            p = platform.get(c['stop_id'])
            if c['trip_id'] in trips and p and p[0] in near and (c.get('pickup_type'),c.get('drop_off_type')) != ('1','1'):
                selected.add(c['trip_id'])
        counts['frequency_trips_skipped'] += len(selected & freq)
        selected -= freq
        masks = service_masks(z, {trips[t]['service_id'] for t in selected}, start,end,ownership)
        calls = defaultdict(list)
        bad = set()
        for r in table(z, 'stop_times'):
            t = r['trip_id']
            if t not in selected or t in bad:
                continue
            try:
                p = platform[r['stop_id']][0]
                a,b = seconds(r['arrival_time']), seconds(r['departure_time'])
                pk,dr = (int(r.get(k) or 0) for k in ('pickup_type','drop_off_type'))
                precision=r.get('timepoint') or '1'
                if precision not in ('0','1'):raise ValueError('Unknown timepoint precision')
                approx=precision=='0'
                if (max(pk,dr)>3 or min(pk,dr)<0 or b<a or b>=14*86400 or (approx and not mixed) or
                    any(r.get(k) for k in ('start_pickup_drop_off_window','end_pickup_drop_off_window'))):
                    raise ValueError('Incomplete scheduled call')
                calls[t].append((int(r['stop_sequence']),p,a,b,pk|(dr<<2)|(16 if approx else 0),r['stop_id']))
            except (ValueError,KeyError):
                bad.add(t)
        local_stations = {}
        for t in sorted(selected):
            c = sorted(calls[t]);trip=trips[t]
            if t in bad or not 2 <= len(c) <= 65535 or any(b[0]==a[0] or b[2]<a[3] for a,b in zip(c,c[1:])):
                counts['untimed_or_invalid_trips_skipped'] += 1
                continue
            if mixed and not any(r[4]<16 and r[4]!=5 for r in c):
                counts['trips_without_exact_passenger_timepoints']+=1
                continue
            if mixed:counts['approximate_calls_kept_out_of_search']+=sum(bool(r[4]&16) for r in c)
            r = routes[trip['route_id']]
            short = trip.get('trip_short_name') or ''
            if not short and trip.get('trip_headsign','').isdecimal():
                short = trip['trip_headsign']
            train = label((r.get('route_short_name') or '').removeprefix('0083_'), short)
            path_calls = []
            for _,p,a,b,flags,sid in c:
                _,anchor,point=platform[sid]
                if (p,anchor) not in local_stations:
                    local_stations[p,anchor] = station_version(p,anchor,versions,counts)
                station = local_stations[p,anchor]
                s=places.setdefault(station,dict(name='',anchor=anchor,points=set()))
                s['name']=rows[p]['stop_name'];s['points'].update((anchor,point))
                path_calls.append((station,a,b,flags))
            pattern = (agency_key(r,agencies), r['route_id'], train, trip.get('direction_id',''), trip.get('trip_headsign',''),
                       tuple(path_calls))
            lanes = patterns.setdefault(pattern,[])
            add_lane(lanes,masks[trip['service_id']]);counts['source_trip_rows']+=1


def build(paths, box, horizon, output, rail_window=False, mixed=False):
    editions = [feed(p,rail_window) for p in paths]
    start,end,effective = epoch_masks(editions)
    refs,opportunities = reference_months(start,end)
    header,nclock = clock_header(editions[0]['zone'],start,end,horizon,refs)
    manifest = dict(profile='RNC2-mixed-timepoints-v1' if mixed else 'RNC1-month-weekday-v1',editions=editions,box_e5=list(box),clock_through=horizon.isoformat(),
                    clock_header_sha256=hashlib.sha256(header).hexdigest())
    edition = hashlib.sha256(json.dumps(manifest,sort_keys=True,separators=(',',':')).encode()).hexdigest()
    outer=expand(box);counts=Counter();places={};patterns={};versions=defaultdict(list)
    for p,mask in zip(paths,effective):
        if mask:
            collect(p,outer,start,end,mask,patterns,places,versions,counts,mixed)
    keys=sorted(places);idx={k:i for i,k in enumerate(keys)}
    names={str(i):places[k]['name'] for k,i in idx.items()}
    # A call uses its parent key. The spatial index includes separate rail platform positions.
    points={str(i):(str(i),*places[k]['anchor']) for k,i in idx.items()}
    for k,i in idx.items():
        for point in sorted(places[k]['points']-{places[k]['anchor']}):
            points[str(len(points))]=(str(i),*point)
    n=(end-start).days+1;calendars={m for lanes in patterns.values() for m in lanes}|{0}
    bits={};service={};typical={}
    for i,mask in enumerate(sorted(calendars)):
        profile=signature_mask(mask,opportunities);typical[mask]=profile
        service[mask]=i;bits[i]=mask|(profile << n)
    def records():
        vehicle=0
        for key,lanes in sorted(patterns.items()):
            stops=[(idx[k],a,b,f,key[2]) for k,a,b,f in key[-1]]
            for mask in lanes or [0]:
                yield vehicle,0,service[mask],stops
                vehicle+=1
    m=dict(edition=edition,box=box,outer=outer,mixed_timepoints=mixed,max_seconds=max((k[-1][-1][2] for k in patterns), default=0))
    stats=write_tables(m,dict(names=names,platforms=points),records(),bits,start,end,utcday(start),n,output,header)
    return dict(manifest=manifest,pack=stats,object_sha256=sha(output),counts=dict(counts),changes=nclock,
                recurring_runs=sum(bool(typical[m]) for lanes in patterns.values() for m in lanes),
                reference_months=[str(EPOCH+DAY*i)[:7] if i>=0 else None for i in refs])


if __name__ == '__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('output',type=Path);p.add_argument('editions',nargs='+',type=Path,help='Oldest to newest; one publisher')
    p.add_argument('--bbox',nargs=4,required=True,metavar=('WEST','SOUTH','EAST','NORTH'))
    p.add_argument('--clock-through',type=date.fromisoformat,default=date(2100,12,31))
    p.add_argument('--rail-window',action='store_true',help='use the calendar rule and exception span of passenger rail in a mixed-mode source; retain the declared feed interval in provenance')
    p.add_argument('--mixed-timepoints',action='store_true',help='write RNC2: keep approximate onward calls and match only exact timepoints')
    args=p.parse_args();print(json.dumps(build(args.editions,box_e5(args.bbox),args.clock_through,args.output,args.rail_window,args.mixed_timepoints),indent=2))
