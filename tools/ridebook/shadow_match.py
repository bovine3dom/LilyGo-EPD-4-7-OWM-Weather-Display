#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Rank eligible train paths from paired RF fades. No train number or network connection required."""
import argparse
from bisect import bisect_left, bisect_right
from dataclasses import dataclass
from datetime import datetime
from itertools import groupby
from math import hypot,isfinite
import json
from pathlib import Path
import struct
import zlib
from field_alignment import DIR,PT,STOP,RUN,CALL,RailPath
from corridor import xy
from rail_shadows import Shadow,portals,replay
from tunnel_windows import ROOT,SURFACE,TUNNEL,UNKNOWN,edge_key,structures,records

@dataclass(frozen=True)
class Candidate:
    key:tuple;label:str;line:str;delay:float;pairs:tuple;coverage:tuple

@dataclass(frozen=True,order=True)
class Score:
    hits:int=0;points:int=0

@dataclass(frozen=True)
class Result:
    candidate:Candidate;score:Score;covered:int

def residual(t,bracket):return max(0,bracket[0]-t,t-bracket[1])

def value(event,pair,margin):
    start,end=pair;duration=end-start
    observed=(event.exit[0]-event.entry[1],event.exit[1]-event.entry[0])
    if duration<=0 or observed[0]<=0:return 0
    de=residual(start,event.entry);dx=residual(end,event.exit);dt=residual(duration,observed)
    # Compare duration separately: an adjustable delay could otherwise explain the wrong tunnel.
    spread=min(120,15+duration*.22);edge=margin+min(60,duration*.08)
    if de>edge or dx>edge or dt>spread:return 0
    return max(1,100-round(25*(de+dx)/edge+35*dt/spread))

def rank(events,candidates,margin=45):
    """One common delay per run, already derived from independent evidence. One portal per RF pair."""
    if margin<=0:raise ValueError('Positive timing margin required')
    events=sorted(events,key=lambda e:e.entry)
    if any(not e.entry[0]<=e.entry[1]<e.exit[0]<=e.exit[1] for e in events) or any(a.exit[1]>b.entry[0] for a,b in zip(events,events[1:])):
        raise ValueError('Overlapping or reversed RF pairs')
    out=[]
    for c in candidates:
        known=[any(l<=e.entry[0] and e.exit[1]<=r for l,r in c.coverage) for e in events]
        # Weighted ordered sequence alignment. Skips allow false fades and missed mapped tunnels.
        previous=[Score()]*(len(c.pairs)+1)
        for e,usable in zip(events,known):
            if not usable:continue
            row=[Score()]
            for k,p in enumerate(c.pairs):
                take=value(e,p,margin);old=previous[k]
                row.append(max(previous[k+1],row[-1],Score(old.hits+1,old.points+take) if take else Score()))
            previous=row
        out.append(Result(c,previous[-1],sum(known)))
    return sorted(out,key=lambda r:(-r.score.hits,-r.score.points,r.candidate.key))

def preference(rows,count):
    # No elimination. An unreadable branch, a single fade, or near-identical evidence leaves identity open.
    if count<2 or len(rows)<2 or any(r.covered!=count for r in rows):return None
    a,b=rows[:2]
    if a.score.hits<2 or 2*a.score.hits<=count or a.score.hits<=b.score.hits:return None
    return a.candidate.key

class FieldLine:
    def __init__(self,line_id,path,edges,table):
        self.line_id=line_id;self.path=path
        ids=[edges.get(edge_key(a,b),UNKNOWN) for a,b in zip(path.xy,path.xy[1:])];self.spans=[]
        for state,segment in groupby(range(len(ids)),key=ids.__getitem__):
            it=iter(segment);lo=hi=next(it)
            for hi in it:pass
            self.spans.append((path.d[lo],path.d[hi+1],state))
        self.pairs=list(portals(self.spans));nd,ns,nr,nc,nz=struct.unpack_from('<5H',table,24)
        sa=34+8*nd;ra=sa+STOP.size*ns;pa=ra+RUN.size*nr;ta=pa+CALL.size*nc
        if len(table)!=ta+nz or table[:4]!=b'RDT1' or zlib.crc32(table[8:])!=struct.unpack_from('<I',table,4)[0]:raise ValueError('Field timetable')
        self.days=list(struct.iter_unpack('<II',table[34:sa]));self.stops=list(STOP.iter_unpack(table[sa:ra]));self.runs=list(RUN.iter_unpack(table[ra:pa]));self.calls=list(CALL.iter_unpack(table[pa:ta]));self.names=table[ta:]
    def text(self,i):return self.names[i:self.names.index(0,i)].decode('latin1')
    def project(self,lon,lat,radius):
        # Return all distinct projections at a crossing. Close parallel tracks form one route hypothesis.
        x,y=xy(lon,lat);hits=[];p=self.path
        for i,((ax,ay),(bx,by)) in enumerate(zip(p.xy,p.xy[1:])):
            if not (min(ax,bx)-radius<=x<=max(ax,bx)+radius and min(ay,by)-radius<=y<=max(ay,by)+radius):continue
            dx,dy=bx-ax,by-ay;ds=dx*dx+dy*dy
            if not ds:continue
            t=max(0,min(1,((x-ax)*dx+(y-ay)*dy)/ds))
            err=hypot(ax+t*dx-x,ay+t*dy-y)
            if err<=radius:hits.append((p.d[i]+t*(p.d[i+1]-p.d[i]),err))
        groups=[]
        for hit in hits:
            if not groups or hit[0]-groups[-1][0][0]>2*radius:groups.append([])
            groups[-1].append(hit)
        return [min(g,key=lambda h:h[1])[0] for g in groups]

def field_lines(book,graph):
    b=book.read_bytes();raw=zlib.decompress(b[8:]);magic,n,width=struct.unpack_from('<4sHH',raw)
    if b[:4]!=b'ZLB1' or len(raw)!=int.from_bytes(b[4:8],'little') or magic!=b'JNY1' or width!=DIR.size:raise ValueError('Journey pack')
    edges=structures(graph);out=[]
    for line in range(n):
        label,*_,off,np,table,size,expected=DIR.unpack_from(raw,8+line*width);path=RailPath(label.partition(b'\0')[0].decode('latin1'),list(PT.iter_unpack(raw[off:off+12*np])))
        data=zlib.decompress(raw[table:table+size]);
        if len(data)!=expected:raise ValueError('Field table size')
        out.append(FieldLine(line,path,edges,data))
    return out

class Clock:
    # Positions increase in the travel direction. UTC includes scheduled station dwell.
    def __init__(self,calls,pace=None):
        self.dir=1 if calls[-1][0]>calls[0][0] else -1;self.calls=[(s*self.dir,a,d,f) for s,a,d,f in calls];self.s=[x[0] for x in self.calls]
        self.profiles={}
        if pace:
            for i,((x,_,d,f),(y,b,_,g)) in enumerate(zip(calls,calls[1:])):
                if b>d and x!=y and not (f|g)&3:self.profiles[i]=pace(x,y,b-d)
    def passing(self,i,s):
        x,_,dep,_=self.calls[i];y,arr,_,_=self.calls[i+1]
        if i in self.profiles:return dep+self.profiles[i].time(s*self.dir)
        return dep+(arr-dep)*(s-x)/(y-x)
    def chain(self,i,t):
        x,_,dep,_=self.calls[i];y,arr,_,_=self.calls[i+1]
        if i in self.profiles:return self.profiles[i].chain(t-dep)
        return self.dir*(x+(y-x)*(t-dep)/(arr-dep))
    def times(self,chain):
        s=chain*self.dir;k=bisect_left(self.s,s)
        if k<len(self.s) and abs(self.s[k]-s)<.01:
            _,a,d,f=self.calls[k];return None if f&1 else (a,d)
        if not 0<k<len(self.s):return None
        l,_,a,f=self.calls[k-1];r,b,_,g=self.calls[k]
        if (f|g)&1 or b<=a or r<=l:return None
        t=self.passing(k-1,s);return t,t
    def coverage(self,spans,shift):
        # Unknown track or approximate calls split coverage. Include the dwell at a known station.
        pieces=[]
        for l,r,state in spans:
            if state==UNKNOWN:continue
            l,r=sorted((l*self.dir,r*self.dir))
            for i,((s,arr,dep,f),(z,b,e,g)) in enumerate(zip(self.calls,self.calls[1:])):
                lo,hi=max(l,s),min(r,z)
                if lo>=hi or (f|g)&1 or b<=dep:continue
                start=arr if lo==s else self.passing(i,lo);end=e if hi==z else self.passing(i,hi)
                pieces.append((start+shift,end+shift))
        merged=[]
        for a,b in sorted(pieces):
            if merged and a<=merged[-1][1]+.01:merged[-1]=(merged[-1][0],max(b,merged[-1][1]))
            else:merged.append((a,b))
        return tuple(merged)

def from_fix(lines,when,lon,lat,radius=100,early=480,late=2700,bearing=None):
    from math import atan2,degrees
    candidates=[]
    for line in lines:
        for seq,chain in enumerate(line.project(lon,lat,radius)):
            j=min(len(line.path.d)-2,max(0,bisect_right(line.path.d,chain)-1));a,b=line.path.xy[j:j+2]
            forward=degrees(atan2(b[0]-a[0],b[1]-a[1]))%360
            for i,(mask,base,first,nm,count) in enumerate(line.runs):
                calls=line.calls[first:first+count]
                for k,(zero,date) in enumerate(line.days):
                    if not mask>>k&1 or not zero+base+calls[0][2]-early<=when<=zero+base+calls[-1][3]+late:continue
                    clock=Clock([(line.stops[n][1],zero+base+a,zero+base+d,f) for n,f,a,d in calls]);times=clock.times(chain)
                    if not times:continue
                    if bearing is not None and abs((bearing-forward-(180 if clock.dir<0 else 0)+180)%360-180)>55:continue
                    shift=when-min(times[1],max(times[0],when))
                    if not -early<=shift<=late:continue
                    pairs=[]
                    for l,r in line.pairs:
                        if clock.dir<0:l,r=r,l
                        p,q=clock.times(l),clock.times(r)
                        if p and q and p[0]<q[1]:pairs.append((p[0]+shift,q[1]+shift))
                    candidates.append(Candidate((line.line_id,i,date,seq),line.text(nm),line.path.title,shift,tuple(sorted(pairs)),clock.coverage(line.spans,shift)))
    return candidates

def catalogue(blob):
    # All times are UTC seconds. Other regional readers supply dated paths from their own railway.
    if blob.get('format')!='rail-shadows-1':raise ValueError('Expected rail-shadows-1')
    def number(x):
        if type(x) not in (int,float) or not isfinite(x):raise ValueError('Invalid UTC time or delay')
        return x
    fix=number(blob['fix_utc']);seen=set();out=[]
    for row in blob['candidates']:
        key=row['id'];delay=number(row['measured_delay_s'])
        if not isinstance(key,str) or not key or key in seen:raise ValueError('Use distinct run/date/path IDs')
        seen.add(key)
        def intervals(rows):
            bounds=[]
            for l,r in rows:
                a,b=number(l)+delay,number(r)+delay
                if b<=a or (bounds and a<bounds[-1][1]):raise ValueError('Expected ordered disjoint time intervals')
                bounds.append((a,b))
            return tuple(bounds)
        known=intervals(row['known_utc']);pairs=intervals(row['portal_pairs_utc'])
        if any(not any(l<=p<q<=r for l,r in known) for p,q in pairs):raise ValueError('Tunnel pair outside known route')
        out.append(Candidate((key,),row['label'],row['line'],delay,pairs,known))
    return fix,out

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('capture',type=Path);p.add_argument('--boot',required=True)
    p.add_argument('--fix',type=float,nargs=2,metavar=('LON','LAT'),help='an independent fix (decimal degrees) before the fades')
    p.add_argument('--at',type=datetime.fromisoformat,help='time of that fix with UTC offset');p.add_argument('--bearing',type=float,help='measured direction of travel, clockwise from north')
    p.add_argument('--paths',type=Path,help='regional reader export: dated candidates, independent delays, UTC tunnel intervals and known coverage')
    p.add_argument('--book',type=Path,default=ROOT/'travel.bin');p.add_argument('--map',type=Path,default=ROOT/'swiss.bin')
    a=p.parse_args()
    if len(a.boot)!=8 or any(c not in '0123456789abcdef' for c in a.boot):p.error('Expected an eight-digit boot ID')
    counts,events,_=replay(records(a.capture,a.boot),[],0)
    if not counts:p.error('No live RF reports for this boot in this capture')
    if not events:print('0 completed fade/recovery pairs; no tunnel vote. Retain the GPS/timetable ranking.');return
    if a.paths:
        if a.fix or a.at or a.bearing is not None:p.error('The regional file contains its own independent fix')
        t,candidates=catalogue(json.loads(a.paths.read_text()))
    else:
        if not a.fix or not a.at or a.at.tzinfo is None:p.error('Supply --fix LON LAT and --at TIME with UTC offset; the RF log omits private coordinates')
        t=a.at.timestamp();candidates=from_fix(field_lines(a.book,a.map),t,*a.fix,bearing=a.bearing)
    events=[e for e in events if e.entry[0]>=t][-8:];rows=rank(events,candidates);key=preference(rows,len(events))
    print(f'{len(rows)} dated route/run candidates; {len(events)} complete RF pairs after the independent fix.')
    for r in rows[:12]:print(f'{r.candidate.label:18} {r.candidate.line:20} {r.score.hits} pairs; {r.covered} covered; anchor delay {r.candidate.delay:+.0f} s')
    print('Tunnel preference:',next((r.candidate.label for r in rows if r.candidate.key==key),'none; keep the candidates'))

if __name__=='__main__':main()
