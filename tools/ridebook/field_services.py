# SPDX-License-Identifier: GPL-3.0-only
"""Collect dated rail calls for the December field journey from local GTFS editions."""
import argparse
from collections import defaultdict
import csv
from datetime import date,timedelta
import gzip
import io
import json
from pathlib import Path
from zipfile import ZipFile
from clip import table,calendar,day_zero,seconds
from bundle import call_flags,digest
from corridor import xy
from national import display
from rail_modes import PASSENGER
from gtfs_ends import observe,ends as service_ends

DATES=[date(2026,12,9)+timedelta(days=i) for i in range(7)]


def in_seat_links(z, index, trips, limits, calendars):
    """Return pairs of retained trip rows, departure-day masks and calendar offsets."""
    if 'transfers.txt' not in z.namelist():return []
    allow=defaultdict(int);deny=defaultdict(int)
    for r in table(z,'transfers'):
        kind=r.get('transfer_type')
        if kind not in ('4','5'):continue
        a,b=r.get('from_trip_id'),r.get('to_trip_id')
        if a not in index or b not in index or a==b:continue
        arrival,departure=limits[a][5],limits[b][2]
        if not arrival or not departure:continue
        # The successor can use the next service day. GTFS also permits
        # 24:xx clocks on the same service day.
        shift=int(seconds(departure)<seconds(arrival))
        if seconds(departure)+shift*86400<seconds(arrival):continue
        days=trips[a][1] & (trips[b][1]>>shift)
        # Some publishers give the transfer its own service calendar.
        if r.get('service_id'):days&=calendars.get(r['service_id'],0)
        if days:(allow if kind=='4' else deny)[index[a],index[b],shift]|=days
    return [[a,b,m,shift] for (a,b,shift),days in sorted(allow.items())
            if (m:=days & ~deny[a,b,shift])]


def collect(feed,label):
    with ZipFile(feed) as z:
        info=next(table(z,'feed_info'),{}) if 'feed_info.txt' in z.namelist() else {}
        mask=calendar(z,DATES)
        for i,d in enumerate(DATES):
            key=d.strftime('%Y%m%d')
            if not (info.get('feed_start_date','')<=key<=(info.get('feed_end_date') or '99999999')):
                for k in mask:mask[k]&=~(1<<i)
        if 'busone_calendar.json' in z.namelist() and json.loads(z.read('busone_calendar.json'))['calendar']['provisional']:
            raise ValueError('use original dated service calendars in this field pack')
        routes={r['route_id']:(r['route_short_name'] or ('TER' if label=='FR' else 'Rail')).removeprefix('0083_')
                for r in table(z,'routes') if int(r['route_type']) in PASSENGER}
        frequencies={r['trip_id'] for r in table(z,'frequencies')} if 'frequencies.txt' in z.namelist() else set()
        trips={}
        for r in table(z,'trips'):
            line=routes.get(r['route_id']);days=mask.get(r['service_id'],0);tid=r['trip_id']
            if not line or not days or tid in frequencies:continue
            num=r.get('trip_short_name') or ''
            if not num and label=='FR' and r.get('trip_headsign','').isdigit():num=r['trip_headsign']
            name=display((line+' '+num).strip()).decode('latin1')
            trips[tid]=(name,days)
        src={r['stop_id']:r for r in table(z,'stops')}
        ids={};places={};names={}
        for sid,r in src.items():
            parent=src.get(r.get('parent_station'),r);k=parent['stop_id']
            names[sid]=parent.get('stop_name') or r.get('stop_name') or ''
            key=(parent.get('didok') or r.get('didok') or k) if label=='CH' else k
            try:lon=float(parent['stop_lon']);lat=float(parent['stop_lat'])
            except (TypeError,ValueError):continue
            if not (6.99<lon<10.15 and 43.58<lat<47.85):continue
            if label=='IT' and lat>=46.4 or label=='FR' and (lat>=44.05 or lon>7.72):continue
            ids[sid]=key
            if key not in places:places[key]=(*xy(lon,lat),display(parent['stop_name']).decode('latin1'))
        by=defaultdict(list);limits={}
        with z.open('stop_times.txt') as fd,io.TextIOWrapper(fd,encoding='utf-8-sig',newline='') as f:
            rows=csv.reader(f);h=next(rows)
            a,b,k,ar,dp=map(h.index,('trip_id','stop_id','stop_sequence','arrival_time','departure_time'))
            pk=h.index('pickup_type') if 'pickup_type' in h else -1;dr=h.index('drop_off_type') if 'drop_off_type' in h else -1
            tp=h.index('timepoint') if 'timepoint' in h else -1
            for r in rows:
                t=r[a]
                if t not in trips:continue
                seq=int(r[k]);observe(limits,t,seq,r[b],r[ar],r[dp])
                sid=ids.get(r[b]);call=None
                if sid is not None and r[ar] and r[dp]:
                    aa,dd=seconds(r[ar]),seconds(r[dp])
                    if dd>=aa:call=[sid,aa,dd,call_flags(int(r[pk] or 0) if pk>=0 else 0,int(r[dr] or 0) if dr>=0 else 0,int(tp>=0 and r[tp]=='0'))]
                by[t].append((seq,call))
        kept=[];used=set();ends=[];index={}
        for t,rows in by.items():
            calls=[v for _,v in sorted(rows,key=lambda a:a[0])]
            if sum(v is not None for v in calls)<2:continue
            index[t]=len(kept)
            used.update(v[0] for v in calls if v);kept.append((*trips[t],calls))
            ends.append(service_ends(limits[t],names))
        links=in_seat_links(z,index,trips,limits,mask)
    station={k:places[k] for k in sorted(used)}
    print(label,feed.name,len(kept),'dated runs',len(station),'stations',flush=True)
    return dict(publisher=label,source=feed.name,sha256=digest(feed),info=info,stations=station,trips=kept,ends=ends,in_seat=links)


def main(cache,only=None):
    d=cache/'journey';sets=[('CH',cache/'schedule'/f'gtfs_fp{y}_20261209.zip') for y in (2026,2027)]
    sets+=[('IT',d/'nap.zip'),('FR',d/'sncf-current.zip')]
    for j,(label,src) in enumerate(sets):
        if only and label!=only:continue
        dst=d/f'calls-{j}.json.gz';obj=collect(src,label)
        with gzip.open(dst.with_suffix('.tmp'),'wt',encoding='utf8',compresslevel=2) as f:json.dump(obj,f,separators=(',',':'),ensure_ascii=False)
        dst.with_suffix('.tmp').replace(dst)


if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__);a.add_argument('cache',type=Path);a.add_argument('--only',choices=('CH','IT','FR'));opt=a.parse_args();main(opt.cache,opt.only)
