#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Generate dated receiver observations along the mapped Walensee railway."""
import argparse
import csv
import datetime as dt
import io
import math
from pathlib import Path
import random
import struct
from zipfile import ZipFile
from zoneinfo import ZoneInfo
from pack import Atlas
from simulate import Trip
import corridor as c


def build(atlas,feed,out):
    trip=Trip(Atlas(atlas));rng=random.Random(4703);day=dt.date(2026,12,10)
    midnight=int(dt.datetime.combine(day,dt.time(),ZoneInfo('Europe/Zurich')).timestamp())
    with ZipFile(feed) as z:
        def rows(n):return list(csv.DictReader(io.TextIOWrapper(z.open(n+'.txt'),encoding='utf-8-sig')))
        sites={p['stop_id']:p for p in rows('stops')};active={p['service_id'] for p in rows('calendar_dates') if p['date']=='20261210' and p['exception_type']=='1'}
        run=next(p['trip_id'] for p in rows('trips') if p['service_id'] in active and p['trip_short_name']=='12341')
        calls=[]
        for p in sorted((p for p in rows('stop_times') if p['trip_id']==run),key=lambda p:int(p['stop_sequence'])):
            site=sites[p['stop_id']];xy=c.xy(float(site['stop_lon']),float(site['stop_lat']))
            tod=lambda s:sum(int(v)*m for v,m in zip(s.split(':'),(3600,60,1)))
            arr=tod(p['arrival_time'])+120;dep=max(tod(p['departure_time'])+120,arr+25)
            calls.append((site['stop_name'],trip.chainage(*xy,range(len(trip.edges))),arr,dep))
    start=next(a for n,s,a,d in calls if n=='Murg')-38;end=calls[-1][3]+15;body=bytearray();missing=0
    for t in range(start,end+1):
        s,v=calls[-1][1],0.
        for (na,a,aa,da),(nb,b,ab,db) in zip(calls,calls[1:]):
            if aa<=t<=da:s,v=a,0.;break
            if da<t<ab:
                dur=ab-da;u=t-da;ramp=min(24.,dur/4);top=(b-a)/(dur-ramp)
                if u<ramp:s,v=a+top*u*u/(2*ramp),top*u/ramp
                elif dur-u<ramp:s,v=b-top*(dur-u)**2/(2*ramp),top*(dur-u)/ramp
                else:s,v=a+top*(u-ramp/2),top
                break
        x,y,ux,uy,_=trip.at(s);lon,lat=c.lonlat(x+rng.gauss(0,3),y+rng.gauss(0,3));gap=any(a<s<b for a,b in trip.gaps) or 113<=t-start<134
        body+=struct.pack('<iiHH',-2147483648 if gap else round(lat*1e7),0 if gap else round(lon*1e7),round(max(0,v+(rng.gauss(0,.15) if v else 0))*100),round(math.degrees(math.atan2(ux,uy))*100)%36000);missing+=gap
    out.write_bytes(struct.pack('<4sII',b'GPS1',midnight+start,len(body)//12)+body)
    print(f'{len(body)//12} seconds, {missing} missing fixes; Murg to Sargans; file contains time, position, speed and course only.')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('atlas',type=Path);p.add_argument('feed',type=Path);p.add_argument('output',type=Path)
    a=p.parse_args();build(a.atlas,a.feed,a.output)
