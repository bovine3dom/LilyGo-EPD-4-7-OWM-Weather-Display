#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare receiver reports with scheduled passage of mapped rail tunnel portals, offline."""
import argparse
from bisect import bisect_right
from collections import Counter, defaultdict
from datetime import date, datetime, time, timedelta
import json
from pathlib import Path
import re
from statistics import median
import struct
import zlib
from zoneinfo import ZoneInfo

ROOT=Path(__file__).resolve().parents[2]/'firmware/atlas_pro'
TUNNEL='tunnel';SURFACE='mapped surface';UNKNOWN='unknown'

def edge_key(a,b):return (a,b) if a<b else (b,a)

def topology(file):
    blob=file.read_bytes();magic,nt,nv,ne,_,g,n,s=struct.unpack_from('<4s7I',blob)
    if magic!=b'CHM1' or len(blob)!=32+g+n+s:raise ValueError('Expected a CHM1 field map')
    data=zlib.decompress(blob[36:32+g]);nodes=[];links=[];pos=0
    if len(data)!=struct.unpack_from('<I',blob,32)[0]:raise ValueError('Geometry size')
    for _ in range(nt):
        x,y,count=struct.unpack_from('<hhH',data,pos);pos+=6
        for _ in range(count):
            u,v,deg=struct.unpack_from('<HHB',data,pos);pos+=5;i=len(nodes);nodes.append((x*1024+u,y*1024+v))
            for _ in range(deg):
                value=0
                for sh in (0,7,14,21):
                    b=data[pos];pos+=1;value|=(b&127)<<sh
                    if b<128:break
                else:raise ValueError('Invalid graph link')
                dest=i+(value>>4)
                if not i<dest<nv:raise ValueError('Invalid graph node')
                links.append((i,dest,value&15))
    if pos!=len(data) or len(links)!=ne or len(nodes)!=nv:raise ValueError('Geometry counts')
    return nodes,links

def structures(file):
    nodes,links=topology(file)
    result={}
    for a,b,flags in links:
        k=edge_key(nodes[a],nodes[b]);state=TUNNEL if flags&1 else SURFACE
        result[k]=state if result.get(k,state)==state else UNKNOWN
    return result

def intervals(path,start,end,dep,arr,edges,pace=None):
    """Use exact endpoint pairs. A nearby tunnel can belong to a different line or level."""
    lo,hi=sorted((start,end));rows=[]
    if lo==hi or dep>=arr:return []
    travel=pace(path,start,end,arr-dep) if pace else None
    def elapsed(m):return travel.time(m) if travel else (m-start)/(end-start)*(arr-dep)
    for i in range(max(0,bisect_right(path.d,lo)-1),len(path.d)-1):
        l,r=path.d[i:i+2]
        # Include the last fraction of a metre when a stop rounds beyond the end vertex.
        if i==0 and -.51<=lo<l:l=lo
        if i==len(path.d)-2 and r<hi<=r+.51:r=hi
        if l>=hi:break
        a,b=max(lo,l),min(hi,r)
        if a>=b:continue
        t,u=sorted(dep+elapsed(m) for m in (a,b))
        state=edges.get(edge_key(*path.xy[i:i+2]),UNKNOWN);rows.append((t,u,state))
    return merge(sorted(rows))

def merge(rows):
    result=[]
    for l,r,state in rows:
        if result and state==result[-1][2] and abs(result[-1][1]-l)<.001:result[-1]=(result[-1][0],r,state)
        else:result.append((l,r,state))
    return result

def combine(variants):
    cuts=sorted({t for rows in variants for l,r,_ in rows for t in (l,r)});out=[]
    for l,r in zip(cuts,cuts[1:]):
        m=(l+r)/2;states={next((s for a,b,s in rows if a<=m<b),UNKNOWN) for rows in variants}
        out.append((l,r,states.pop() if len(states)==1 else UNKNOWN))
    return merge(out)

def timetable(book,mapfile,day,train,lines,delay,pace=None):
    from field_alignment import field_index
    tz=ZoneInfo('Europe/Zurich');mid=lambda d:int(datetime.combine(d,time(),tz).timestamp())
    paths,index=field_index(book,mid(day),mid(day+timedelta(days=1)),label=train);edges=structures(mapfile);legs=[]
    for (_,dep,arr),options in sorted(index.items(),key=lambda entry:entry[0][1:]):
        options=[w for w in options if not lines or paths[w.line].title in lines]
        if not options:continue
        dep+=delay;arr+=delay
        names={(w.first_name,w.last_name) for w in options}
        variants=[intervals(paths[w.line],w.start,w.end,dep,arr,edges,pace) for w in options]
        rows=combine(variants) if len(names)==1 and all(variants) else [(dep,arr,UNKNOWN)]
        a,b=next(iter(names)) if len(names)==1 else ('?','?');legs.append((a,b,rows))
    return legs

def timeline(legs):
    spans=[];last=None
    for start,end,rows in legs:
        if not rows:continue
        l,_,state=rows[0]
        if last:
            station,arrival,old=last
            if station==start and start!='?' and old==state and 0<l-arrival<=900:
                spans.append((arrival,l,state))
        spans.extend(rows);last=end,rows[-1][1],rows[-1][2]
    return merge(sorted(spans))

def exposure(spans,when,margin):
    # Keep both ends of the margin inside one mapped regime.
    a,b=when-margin,when+margin
    match={s for l,r,s in spans if l<=a and b<r}
    if len(match)!=1 or any(s not in match and l<=b and r>a for l,r,s in spans):return 'uncertain'
    s=match.pop();return 'uncertain' if s==UNKNOWN else s

GNSS=re.compile(r'^GNSS baud=\d+ rail=(\d+) .*? bad=(\d+) .*? gga=(\d+) .*? used=(-?\d+) .*? q=(\d+) ')

def records(path,boot=None):
    # The laptop timestamps serial chunks. One sentence can cross several chunks.
    pending='';current=None
    with path.open() as f:
        for entry in map(json.loads,f):
            *parts,pending=(pending+(entry.get('data') or '')).split('\n')
            for line in parts:
                line=line.rstrip('\r')
                if line.startswith('POWER boot='):current=line[11:19]
                if boot is None or boot==current:yield entry['time'],line

def summary(path,spans,margin,boot=None):
    counts=defaultdict(Counter);fourths=defaultdict(list);missing=Counter();seen=set()
    for t,line in records(path,boot):
        m=GNSS.match(line)
        if m and int(m[1]):counts[exposure(spans,t,margin)][int(m[5])]+=1
        if not line.startswith('RF ms='):continue
        fields=dict(t.split('=',1) for t in line.split()[1:] if '=' in t)
        try:v=int(fields['fourth'])
        except (ValueError,KeyError):continue
        group=exposure(spans,t,margin);seen.add(group)
        if v<0:missing[group]+=1
        else:fourths[group].append(v)
    return dict(counts),{k:{'samples':len(fourths[k])+missing[k],'fewer_than_four':missing[k],
                            'median_fourth_dbhz':median(fourths[k]) if fourths[k] else None} for k in sorted(seen)}

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('day',type=date.fromisoformat);p.add_argument('service',help='exact field label, e.g. IR26 2319')
    p.add_argument('--line',action='append',default=[],help='restrict to a confirmed field section; repeat for through journeys')
    p.add_argument('--delay-seconds',type=int,default=0);p.add_argument('--guard-seconds',type=int,default=60)
    p.add_argument('--profile',type=Path,help='optional line_pace.py file for running times')
    p.add_argument('--map',type=Path,default=ROOT/'swiss.bin');p.add_argument('--book',type=Path,default=ROOT/'travel.bin')
    p.add_argument('--at',help='show the estimate at HH:MM[:SS] local time, or now')
    p.add_argument('--serial-jsonl',type=Path,help='laptop device-logs capture on live GPS (use /dev/stdin for a pipe)')
    p.add_argument('--boot',help='include only this eight-digit boot ID; start capture before its POWER line')
    a=p.parse_args();tz=ZoneInfo('Europe/Zurich');clock=lambda t:datetime.fromtimestamp(t,tz).strftime('%H:%M:%S')
    if a.boot and not re.fullmatch('[a-f0-9]{8}',a.boot):p.error('Expected an eight-digit boot ID')
    if a.guard_seconds<0:p.error('Select a positive guard or zero')
    from line_pace import reader
    pace=reader(a.book,a.profile) if a.profile else None
    legs=timetable(a.book,a.map,a.day,a.service,a.line,a.delay_seconds,pace)
    if not legs:p.error('No dated calls for that service in the selected field sections')
    spans=timeline(legs)
    if a.at:
        if a.at=='now':
            observed=datetime.now(tz)
            if observed.date()!=a.day:p.error('Select the current service date for --at now')
        else:
            try:observed=datetime.combine(a.day,time.fromisoformat(a.at),tz)
            except ValueError:p.error('Supply local time as HH:MM or HH:MM:SS')
        when=observed.timestamp();print(f'{clock(when)}  {exposure(spans,when,a.guard_seconds)} (±{a.guard_seconds} s)')
        for l,r,s in spans:
            if l<=when<r:print(f'{clock(round(l))}–{clock(round(r))}  {s} on the selected timetable path')
    else:
        for start,end,rows in legs:
            for l,r,s in rows:print(f'{clock(round(l))}–{clock(round(r))}  {s:14}  {start} → {end}')
    if a.serial_jsonl:
        counts,rf=summary(a.serial_jsonl,spans,a.guard_seconds,a.boot)
        print('Receiver status snapshots, grouped by GGA quality:',json.dumps(counts,sort_keys=True))
        if rf:print('Fourth satellite signal, by route exposure:',json.dumps(rf,sort_keys=True))

if __name__=='__main__':main()
