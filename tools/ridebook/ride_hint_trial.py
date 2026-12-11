#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Find services that explain optional boarding, alighting and delay hints. Offline field-feed trial."""
import argparse
from dataclasses import dataclass
from datetime import datetime
import gzip
import json
from math import hypot,isfinite,sqrt
from pathlib import Path
import struct
from clip import day_zero
from field_book import uid
from field_services import DATES
from station_hint import APP,plain,ranks,search,stations


@dataclass(frozen=True)
class DelayHint:
    seconds: float
    utc: float
    sigma: float = 120  # initial engineering setting for a rider estimate, seconds
    def distance(self,windows,now):
        if not all(map(isfinite,(self.seconds,self.utc,self.sigma,now))) or now<self.utc or self.sigma<=0:raise ValueError('Check the time and precision of the hint')
        # A soft rank only. An old estimate keeps its mean while the range of plausible delay grows.
        spread=hypot(self.sigma,sqrt(now-self.utc))
        return min(max(0,lo-self.seconds,self.seconds-hi) for lo,hi in windows)/spread


def travel_times(seq,start,end,bounds):
    """Possible intervals aboard this service. Include repeated calls; use intermediate stops as well as terminals."""
    board=[(i,c[2]) for i,c in enumerate(seq) if c and c[0]==start and not c[3]&2] if start else [(-1,bounds[0])]
    leave=[(i,c[1]) for i,c in enumerate(seq) if c and c[0]==end and not c[3]&2] if end else [(len(seq),bounds[1])]
    return sorted({(a,b) for i,a in board for j,b in leave if i<j and a is not None and b is not None and a<=b})


def choice(query,index,weights):
    if not query:return None
    if query.isdecimal() and int(query) in index:return int(query)
    hits=search(index,query,weights,limit=len(index));exact=[s for s in hits if plain(s.name.casefold())==plain(query.casefold())]
    options=exact or hits
    if len(options)==1:return options[0].id
    raise ValueError(f'{query}: '+(', '.join(f'{s.name} ({s.id})' for s in options[:8]) if options else 'no matching station'))


def candidates(cache,places,start,end,when,hint):
    data=places.read_bytes();_,n,_,_=struct.unpack_from('<4sHHI',data)
    alias=dict(struct.iter_unpack('<II',data[12+14*n:]));rows=[]
    dates=[(n,d,day_zero(d)) for n,d in enumerate(DATES) if -21600<=when-day_zero(d)<=3*86400]
    for path in sorted((cache/'journey').glob('calls-*.json.gz')):
        with gzip.open(path,'rt') as f:src=json.load(f)
        ids={k:uid(src['publisher'],k) for k in src['stations']};ids={k:alias.get(v,v) for k,v in ids.items()}
        known=set(ids.values())
        if any(s and s not in known for s in (start,end)):continue
        for index,((label,mask,seq),ends) in enumerate(zip(src['trips'],src['ends'],strict=True)):
            calls=[(ids[c[0]],*c[1:]) if c else None for c in seq];bounds=[e[1] if e else None for e in ends]
            spans=travel_times(calls,start,end,bounds)
            if not spans:continue
            for n,date,zero in dates:
                if mask>>n&1:
                    windows=[(when-zero-b,when-zero-a) for a,b in spans];rank=hint.distance(windows,when)
                    rows.append((rank,date,label,path.name,index,ends,windows))
    return sorted(rows,key=lambda r:r[:5])


def main():
    local=Path.home()/'projects/departures/make_station_list/friendly_stations_with_distance.json'
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('cache',type=Path);p.add_argument('--board');p.add_argument('--alight');p.add_argument('--ranks',type=Path,default=local if local.is_file() else None)
    p.add_argument('--at',type=datetime.fromisoformat,required=True,help='time aboard, with UTC offset');p.add_argument('--delay-min',type=float,help='reported signed delay in minutes');p.add_argument('--reported-at',type=datetime.fromisoformat,help='original entry time, with UTC offset');p.add_argument('--limit',type=int,default=5)
    a=p.parse_args();reported=a.reported_at or a.at
    if not (a.board or a.alight) or not 1<=a.limit<=20:p.error('Supply a boarding or alighting station and a limit of 1–20')
    if a.at.tzinfo is None or reported.tzinfo is None or reported>a.at:p.error('Supply dated observations with UTC offsets in time order')
    if a.reported_at and a.delay_min is None:p.error('Supply the reported delay with its time')
    if a.delay_min is not None and not isfinite(a.delay_min):p.error('Supply a finite delay')
    places=APP/'places.bin';index=stations(APP/'travel.bin',places);weights=ranks(a.ranks)
    try:start,end=choice(a.board,index,weights),choice(a.alight,index,weights)
    except ValueError as e:p.error(str(e))
    when=a.at.timestamp();hint=DelayHint(60*(a.delay_min or 0),reported.timestamp(),120 if a.delay_min is not None else 600)
    rows=candidates(a.cache,places,start,end,when,hint);ties=sum(r[0]==rows[0][0] for r in rows) if rows else 0
    print(f'{len(rows)} dated records serve the supplied stops in order; {ties} share the best time score. GPS optional.')
    def terminal(side):return f'{side[0]} {side[1]//3600:02}:{side[1]//60%60:02}' if side else '?'
    for rank,date,label,_,_,ends,windows in rows[:a.limit]:print(f'{date}  {label:14} {terminal(ends[0])} -> {terminal(ends[1])}  residual {rank:.1f} sigma')


if __name__=='__main__':main()
