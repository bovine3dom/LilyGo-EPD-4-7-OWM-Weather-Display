# SPDX-License-Identifier: GPL-3.0-only
"""Project a dated Swiss GTFS Schedule ZIP onto the Zürich–Chur atlas, on the host."""
import argparse
import csv
import hashlib
import io
import json
import math
import sys
from collections import defaultdict
from datetime import date, datetime, time, timedelta
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from zoneinfo import ZoneInfo

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE.parent / 'field_atlas'))
from pack import Atlas
from simulate import Trip

ZONE = 'Europe/Zurich'
WEEK = 'monday tuesday wednesday thursday friday saturday sunday'.split()
SOURCE = 'https://opentransportdata.swiss'


def ymd(d): return d.strftime('%Y%m%d')


def day_zero(d, zone=ZONE):
    # GTFS counts seconds from local noon minus twelve elapsed hours, including on DST days.
    return int(datetime.combine(d, time(12), ZoneInfo(zone)).timestamp()) - 43200


def seconds(value):
    h, m, s = map(int, value.split(':'))
    if h < 0 or not 0 <= m < 60 or not 0 <= s < 60: raise ValueError(f'GTFS time: {value}')
    return h*3600 + m*60 + s


def clock(t): return f'{t//3600:02}:{t//60%60:02}:{t%60:02}'


def table(z, name):
    with z.open(name+'.txt') as f, io.TextIOWrapper(f, encoding='utf-8-sig', newline='') as stream:
        yield from csv.DictReader(stream)


def calendar(z, dates):
    keys = [ymd(d) for d in dates]; bits = {k: 1 << i for i, k in enumerate(keys)}
    masks = defaultdict(int)
    if 'calendar.txt' in z.namelist():
        for r in table(z, 'calendar'):
            masks[r['service_id']] = sum(bits[k] for k, d in zip(keys, dates) if
                r['start_date'] <= k <= r['end_date'] and r[WEEK[d.weekday()]] == '1')
    if 'calendar_dates.txt' in z.namelist():
        with z.open('calendar_dates.txt') as f, io.TextIOWrapper(f, encoding='utf-8-sig', newline='') as s:
            rows = csv.reader(s); hdr = next(rows); a,b,c = map(hdr.index, ('service_id','date','exception_type'))
            for row in rows:
                bit = bits.get(row[b], 0)
                if bit:
                    if row[c] == '1': masks[row[a]] |= bit
                    elif row[c] == '2': masks[row[a]] &= ~bit
                    else: raise ValueError('unknown calendar exception')
    return masks


def station_aliases(z, atlas_path):
    with (HERE/'stations.csv').open() as f:
        wanted = {r['didok']:r['name'] for r in csv.DictReader(f)}
    selected = {}; aliases = {}; parents = {}; points = {}
    for r in table(z, 'stops'):
        key = r.get('didok', ''); sid = r['stop_id']
        if r.get('parent_station'): parents[sid] = r['parent_station']
        if key not in wanted: continue
        aliases[sid] = key
        if key not in selected or r['location_type'] == '1':
            selected[key] = r
    for sid, parent in parents.items():
        if parent in aliases: aliases[sid] = aliases[parent]
    if set(selected) != set(wanted): raise ValueError(f'missing station IDs: {wanted.keys()-selected.keys()}')
    atlas = Atlas(atlas_path); rail = Trip(atlas); mx,my = atlas.meta['metres_per_degree']; lon0,lat0 = atlas.meta['origin_lon_lat']
    for key,r in selected.items():
        x,y = (float(r['stop_lon'])-lon0)*mx, (float(r['stop_lat'])-lat0)*my
        s = rail.chainage(x,y,range(len(rail.edges))); error = math.dist((x,y),rail.at(s)[:2])
        if error > 450: raise ValueError(f"check station {key} {r['stop_name']}: {error:.0f} m from reference")
        points[key] = dict(name=r['stop_name'], lat=r['stop_lat'], lon=r['stop_lon'], metres=round(s))
    return aliases,points


def split_calls(rows, points):
    """Keep contiguous, monotonic runs. A call outside the corridor breaks a run."""
    run = []; direction = 0
    for _, call in sorted(rows, key=lambda x:x[0]):
        if call is None:
            if len(run) >= 2: yield run
            run = []; direction = 0; continue
        if run:
            diff = points[call[0]]['metres'] - points[run[-1][0]]['metres']
            if not diff or call[1] < run[-1][2]:
                if len(run) >= 2: yield run
                run = []; direction = 0
            else:
                sign = 1 if diff>0 else -1
                if direction and direction != sign:
                    if len(run) >= 2: yield run
                    run = [run[-1]]
                direction = sign
        run.append(call)
    if len(run) >= 2: yield run


def collect(z, dates, aliases, points, info):
    masks = calendar(z, dates)
    valid = sum(1<<i for i,d in enumerate(dates) if info['feed_start_date']<=ymd(d)<=info['feed_end_date'])
    routes = {r['route_id']:r for r in table(z,'routes') if int(r['route_type']) == 2 or 100<=int(r['route_type'])<200}
    agencies = {r['agency_id']:r for r in table(z,'agency')}
    freq = {r['trip_id'] for r in table(z,'frequencies')} if 'frequencies.txt' in z.namelist() else set()
    trips = {t['trip_id']:t for t in table(z,'trips') if t['route_id'] in routes and masks.get(t['service_id'],0)&valid}
    by_trip = defaultdict(list); hits = set(); excluded = set(); bad = 0
    with z.open('stop_times.txt') as f, io.TextIOWrapper(f, encoding='utf-8-sig',newline='') as s:
        rows=csv.reader(s); h=next(rows)
        tid,seq,st,arr,dep=map(h.index,('trip_id','stop_sequence','stop_id','arrival_time','departure_time'))
        pick=h.index('pickup_type') if 'pickup_type' in h else None
        drop=h.index('drop_off_type') if 'drop_off_type' in h else None
        tp=h.index('timepoint') if 'timepoint' in h else None
        for row in rows:
            t=row[tid]
            if t not in trips: continue
            code=aliases.get(row[st]); call=None
            if t in freq:
                if code: excluded.add(t)
                continue
            if code and row[arr] and row[dep]:
                a,b=seconds(row[arr]),seconds(row[dep]); pk=int(row[pick] or 0) if pick is not None else 0; dr=int(row[drop] or 0) if drop is not None else 0
                if b>=a and b-a<65536:
                    call=(code,a,b,pk,dr,int(tp is not None and row[tp]=='0')); hits.add(t)
                else: bad+=1
            elif code: bad+=1
            by_trip[t].append((int(row[seq]),call))
    chosen=[]; used_agencies=set()
    for t in sorted(hits):
        trip=trips[t]; route=routes[trip['route_id']]
        for calls in split_calls(by_trip[t],points):
            chosen.append(dict(src=t, original=trip.get('original_trip_id',''), rid=route['route_id'], line=route['route_short_name'] or route['route_desc'],
                number=trip['trip_short_name'],head=trip['trip_headsign'],mask=masks[trip['service_id']]&valid,calls=calls))
            used_agencies.add(route['agency_id'])
    for agency in used_agencies:
        zone=agencies[agency]['agency_timezone']
        if any(day_zero(d,zone)!=day_zero(d) for d in dates): raise ValueError(f'add timezone support for {zone}')
    if not chosen: raise ValueError('no eligible train runs')
    return chosen,routes,agencies,dict(frequency_trips_touching_anchors_omitted=len(excluded),untimed_or_invalid_anchor_calls=bad)


def put(z,name,fields,rows):
    s=io.StringIO(newline=''); w=csv.writer(s,lineterminator='\n'); w.writerow(fields.split()); w.writerows(rows)
    z.writestr(name+'.txt',s.getvalue())


def export(path, runs, routes, agencies, points, dates):
    used_routes=sorted({r['rid'] for r in runs}); used_agencies=sorted({routes[r]['agency_id'] for r in used_routes})
    # Dense identifiers give the companion table a stable index within this build. Preserve source IDs on the host.
    for i,r in enumerate(runs): r['id']=f't{i:05d}'
    with ZipFile(path,'w',ZIP_DEFLATED) as z:
        put(z,'agency','agency_id agency_name agency_url agency_timezone',((a,agencies[a]['agency_name'],agencies[a]['agency_url'],agencies[a]['agency_timezone']) for a in used_agencies))
        put(z,'routes','route_id agency_id route_short_name route_long_name route_type',((k,routes[k]['agency_id'],routes[k]['route_short_name'],routes[k]['route_long_name'],routes[k]['route_type']) for k in used_routes))
        put(z,'stops','stop_id stop_name stop_lat stop_lon',((k,p['name'],p['lat'],p['lon']) for k,p in sorted(points.items())))
        put(z,'trips','route_id service_id trip_id trip_headsign trip_short_name direction_id',((r['rid'],r['mask'],r['id'],r['head'],r['number'],int(points[r['calls'][0][0]]['metres']>points[r['calls'][-1][0]]['metres'])) for r in runs))
        put(z,'calendar_dates','service_id date exception_type',((m,ymd(d),1) for m in sorted({r['mask'] for r in runs}) for i,d in enumerate(dates) if (m>>i)&1))
        put(z,'stop_times','trip_id stop_sequence stop_id arrival_time departure_time pickup_type drop_off_type timepoint',((r['id'],i,k,clock(a),clock(b),pk,dr,1-ap) for r in runs for i,(k,a,b,pk,dr,ap) in enumerate(r['calls'],1)))


def build(args):
    if not 1<=args.days<=31: raise ValueError('choose 1 through 31 civil days')
    dates=[args.start+timedelta(days=n) for n in range(-1,args.days)]
    out=args.out;out.mkdir(parents=True,exist_ok=True)
    with ZipFile(args.feed) as z:
        info=next(table(z,'feed_info'))
        if not (info['feed_start_date']<=ymd(args.start)<=ymd(dates[-1])<=info['feed_end_date']):raise ValueError('select a separate pack for each timetable year')
        aliases,points=station_aliases(z,args.atlas)
        runs,routes,agencies,extra=collect(z,dates,aliases,points,info)
    export(out/'corridor.zip',runs,routes,agencies,points,dates)
    with args.feed.open('rb') as f:sha=hashlib.file_digest(f,'sha256').hexdigest()
    meta=dict(source=SOURCE,source_file=args.feed.name,source_sha256=sha,feed=info['feed_version'],feed_span=[info['feed_start_date'],info['feed_end_date']],
              first=args.start.isoformat(),last=dates[-1].isoformat(),timezone=ZONE,source_bytes=args.feed.stat().st_size,**extra)
    data=dict(meta=meta,days=[day_zero(d) for d in dates],points=points,runs=runs)
    (out/'oracle.json').write_text(json.dumps(data,ensure_ascii=False,separators=(',',':')))
    print(len(runs),'runs,',sum(len(r['calls']) for r in runs),'stop calls;',meta,flush=True)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('feed',type=Path);p.add_argument('out',type=Path)
    p.add_argument('--start',required=True,type=date.fromisoformat);p.add_argument('--days',required=True,type=int)
    p.add_argument('--atlas',type=Path,default=ROOT/'examples/field-atlas/zurich-chur/trip.atlas');build(p.parse_args())
