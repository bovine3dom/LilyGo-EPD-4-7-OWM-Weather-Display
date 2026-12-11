#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Read the laptop's LGS1 log. Print receiver diagnostics for the latest observed boot. Keep coordinates private."""
import argparse
from bisect import bisect_left, bisect_right
from collections import Counter, defaultdict
from datetime import datetime, timezone
import json
from pathlib import Path
import re
import struct
import time


def records(path,start,end=None):
    with path.open('rb') as f:
        if f.read(4)!=b'LGS1':raise ValueError('Expected an LGS1 laptop log')
        partial=b'';size=path.stat().st_size
        while f.tell()+10<=size:
            h=f.read(10)
            if len(h)!=10:break
            ms,n=struct.unpack('<QH',h);t=ms/1000
            if f.tell()+n>size or (end is not None and t>end):break
            if t<start:f.seek(n,1);continue
            parts=(partial+f.read(n)).split(b'\n');partial=parts.pop()[-2048:]
            for s in parts:yield t,s.rstrip(b'\r').decode('ascii','replace')


def summary(rows,now):
    def iso(t):return datetime.fromtimestamp(t,timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')
    rf=[];gnss={};edges=[];loss=[];range_timeouts=[];observations=defaultdict(list);raw=Counter();channels=defaultdict(lambda:defaultdict(Counter));lastms=None
    def clear():rf.clear();gnss.clear();edges.clear();loss.clear();range_timeouts.clear();observations.clear();raw.clear();channels.clear()
    for t,line in rows:
        msg=line.partition(' ')[0]
        if msg not in ('RF','RFBOOT','RFEDGE','GNSS','RXNAV','RXRAW'):continue
        v=dict(re.findall(r'(\w+)=([^ ]+)',line))
        try:
            if msg=='RFBOOT' or (msg=='RF' and lastms is not None and int(v['ms'])<lastms):clear();lastms=None
            if msg=='RF':
                lastms=int(v['ms']);rf.append((t,lastms,int(v['q']),int(v['used']),int(v['dim']),v['rmc'],v['mode'],int(v['ge25']),int(v['fourth'])))
            elif msg=='GNSS' and 'baud' in v:gnss={k:int(v[k]) for k in ('fix','q','used','age_ms','bad','rail')};gnss['utc']=iso(t)
            elif msg=='RFEDGE':
                q=int(v['q']);edges.append([iso(t),q,int(v['used'])]);
                if q not in range(1,6):loss.append(int(v['ms']))
            elif msg=='RXRAW':raw[v['part']]+=1
            elif msg=='RXNAV':
                part=v['part'];result=v['result'];values=[int(i) for i in v['values'].split(',')];observations[part].append((t,result,values))
                if part=='ranges' and result=='timeout' and v.get('ack')=='1' and 'ms' in v:range_timeouts.append(int(v['ms']))
                if (part in ('gps','glo') and result=='ok' and len(values)==6 and lastms is not None and
                        0<=int(v['ms'])-lastms<=5500 and 0<=values[5]<=values[4]<=values[0]):
                    # NAV channel flags are counts. They contain neither absolute ranges nor satellite coordinates.
                    c=channels[part][str(rf[-1][2])];c['reports']+=1;c['two_ranges_with_orbits']+=int(values[5]>=2);c['max_ranges_with_orbits']=max(c['max_ranges_with_orbits'],values[5])
        except (KeyError,ValueError):continue
    if not rf:return {'rf_samples':0,'raw_packets':dict(raw),'latest_gnss':gnss}
    def measured(r):return 1<=r[2]<=5 and r[5]=='A' and r[6] not in ('E','N','S')
    intervals=[];fixed=[r for r in rf if measured(r)];runs=[];loss.sort()
    for a in rf:
        t,ms=a[:2];good=measured(a)
        if (not runs or runs[-1][0]!=good or ms-runs[-1][2]>16000 or
            (good and bisect_right(loss,ms)!=bisect_right(loss,runs[-1][2])) or
            abs((t-runs[-1][4])*1000-(ms-runs[-1][2]))>16000):runs.append([good,ms,ms,t,t])
        else:runs[-1][2]=ms;runs[-1][4]=t
    for _,a,b,t,u in sorted((r for r in runs if r[0]),key=lambda r:r[2]-r[1],reverse=True)[:3]:intervals.append([iso(t),iso(u),round((b-a)/1000)])
    def sample(r):return dict(utc=iso(r[0]),quality=r[2],used=r[3],dimension=r[4],rmc=r[5],mode=r[6],at_25=r[7],fourth_dbhz=r[8])
    # RXNAV timestamps the end of the five-second wait. Require independent RF samples on both sides.
    ms=[r[1] for r in rf];fixed_through=0
    for at in range_timeouts:
        lo=bisect_right(ms,at-5000)-1;hi=bisect_left(ms,at)
        if lo<0 or hi==len(ms) or at-5000-ms[lo]>5500 or ms[hi]-at>5500:continue
        if bisect_left(loss,ms[lo])==bisect_right(loss,ms[hi]) and all(measured(r) for r in rf[lo:hi+1]):fixed_through+=1
    nav={}
    for part,items in observations.items():
        ok=[v for _,s,v in items if s=='ok' and len(v)>=3];nav[part]=dict(results=dict(Counter(s for _,s,_ in items)),last=items[-1][2],last_utc=iso(items[-1][0]))
        if part=='ranges' and ok:nav[part]['max_valid_ranges']=max(v[1] for v in ok);nav[part]['max_valid_gps']=max(v[2] for v in ok)
    return dict(observed_at=iso(now),first_rf=iso(rf[0][0]),latest=sample(rf[-1]),log_age_s=round(now-rf[-1][0]),rf_samples=len(rf),
                fixed_samples=len(fixed),first_fix=sample(fixed[0]) if fixed else None,last_fix=sample(fixed[-1]) if fixed else None,
                longest_sampled_fix_spans_utc_s=intervals,edge_count=len(edges),latest_edges_utc_q_used=edges[-6:],latest_gnss=gnss,raw_packets=dict(raw),nav=nav,channel_counts_by_nearby_gga_quality=channels,
                range_timeouts={'acknowledged':len(range_timeouts),'bracketed_by_measured_fix':fixed_through})


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--log',type=Path,default=Path.home()/'.local/state/lilygo-serial/serial.log');p.add_argument('--minutes',type=int,default=85);p.add_argument('--end',type=float,help='End the sample at this Unix timestamp');a=p.parse_args()
    now=time.time() if a.end is None else a.end;print(json.dumps(summary(records(a.log,now-60*a.minutes,now),now),separators=(',',':')))
