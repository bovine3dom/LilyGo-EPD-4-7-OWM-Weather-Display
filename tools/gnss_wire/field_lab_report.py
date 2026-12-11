#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Summarize the field GNSS experiment on the logging laptop. Keep positions and packet bytes local."""
import argparse
from collections import Counter, defaultdict
import json
from math import dist,isfinite
from pathlib import Path
import re
import struct
import sys
import time
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'ridebook'))
from recent_receiver import records

class LabReport:
    def __init__(self):
        self.parts={};self.groups=defaultdict(dict);self.nav=Counter();self.stage={};self.saved={};self.completed=[];self.last_gnss={};self.quality={};self.boot=None
        self.bad=self.incomplete=self.raw=self.distances=self.geometries=self.orbit_rows=self.moving_residual=self.same_reference=self.residual_comparisons=0
        self.max_ch=0;self.matched=Counter();self.prev={};self.latest={};self.samples=Counter()
    def data(self,f):
        boot=f['boot'];r=int(f['round']);part=f['part'];ms=int(f['ms']);n=int(f['n']);off=int(f['off']);chunk=bytes.fromhex(f['hex'])
        if part not in ('sol','gps','glo','clock','ranges','sv-before') or not (0<n<=1552 and off%64==0 and 0<=off<n and len(chunk)==min(n-off,64)):raise ValueError('packet chunk')
        key=(boot,r,ms,part,n)
        if off==0:
            for old in list(self.parts):
                if old[3]==part:self.parts.pop(old);self.incomplete+=1
            self.parts[key]=bytearray()
        p=self.parts.get(key)
        if p is None:return
        if len(p)!=off:self.parts.pop(key);self.incomplete+=1;return
        p.extend(chunk)
        if len(p)!=n:return
        self.parts.pop(key);self.packet(boot,r,ms,part,p)
    def packet(self,boot,r,ms,part,p):
        n=len(p);self.nav[part]+=1
        if part=='ranges':
            if n<16 or p[11]>32 or n!=16+p[11]*32:raise ValueError('range layout')
            self.raw+=1
            for at in range(16,n,32):
                pr=struct.unpack_from('<d',p,at)[0]
                self.distances+=int(bool(p[at+30]&1) and isfinite(pr) and pr>0)
            return
        if part=='sv-before':
            if n<16 or p[10]>32 or n!=16+p[10]*48:raise ValueError('geometry layout')
            self.geometries+=1;return
        if n<4:raise ValueError('tick')
        tick=struct.unpack_from('<I',p)[0]
        for old in list(self.groups):
            if old[:2]!=(boot,r):self.groups.pop(old)
        g=self.groups[boot,r,tick]
        if part=='sol':
            if n!=72 or p[4]>8 or p[5]>8:raise ValueError('solution')
            ecef=struct.unpack_from('<ddd',p,24);g[part]=(p[4],p[8],ecef if all(map(isfinite,ecef)) and 5e6<dist(ecef,(0,0,0))<7e6 else None)
        elif part=='clock':
            if n!=64:raise ValueError('clock')
            g[part]=(p[31],p[63])
        else:
            if n<8 or p[4]>32 or p[5]>p[4] or n!=8+12*p[4] or p[6]!=(0 if part=='gps' else 2):raise ValueError('channels')
            rows={}
            for i in range(p[4]):
                _,sv,flags,q,_,elev,az,res=struct.unpack_from('<BBBBBbhf',p,8+12*i)
                if sv and q&1 and flags&0xd0==0xc0 and isfinite(res) and -90<=elev<=90 and 0<=az<=360:rows[sv]=res
            g[part]=rows
        for system in ('gps','glo'):
            if 'sol' not in g or 'clock' not in g or system not in g or system+'-done' in g:continue
            g[system+'-done']=True;state,used,ref=g['sol'];rows=g[system];n=len(rows);self.orbit_rows+=n;self.max_ch=max(self.max_ch,n)
            self.matched[system]+=1;q=self.quality.get(boot,(-20000,-1));q=q[1] if 0<=ms-q[0]<=5500 else -1
            self.samples[f'{system}:q{q}:sol{state}']+=1
            self.latest[system]=dict(position_state=state,used=used,clock_flags=g['clock'][system=='glo'],gga_quality=q,orbit_channels=n)
            prior=self.prev.get((boot,system));self.prev[boot,system]=(tick,state,ref,rows)
            if prior and 0<(tick-prior[0])%2**32<=190000 and prior[1]==state==3 and ref and prior[2] and dist(ref,prior[2])<0.05:
                self.same_reference+=1
                # Single differences cancel a common clock term. Compare the same two IDs across both epochs.
                shared=sorted(set(rows)&prior[3].keys());changes=[rows[id]-prior[3][id] for id in shared]
                if len(changes)>=2:self.residual_comparisons+=1;self.moving_residual+=max(changes)-min(changes)>0.1
    def line(self,t,line):
        label,_,rest=line.partition(' ')
        if label not in ('RXLABDATA','GNSS','RXLAB','RXLABSAVE','RF','RFEDGE','POWER'):return
        v=dict(re.findall(r'(\w+)=([^ ]+)',rest))
        try:
            if label=='POWER' and 'boot' in v:self.boot=v['boot']
            elif label in ('RF','RFEDGE'):self.quality[self.boot]=(int(v['ms']),int(v['q']))
            elif label=='GNSS' and 'baud' in v:self.last_gnss={k:int(v[k]) for k in ('fix','q','used','bad','rail')}
            elif label=='RXLABDATA':self.boot=v['boot'];self.data(v)
            elif label=='RXLABSAVE' and 'boot' in v:
                self.saved={k:int(v[k]) for k in ('ms','complete','ctrl','ranges','valid_pr','geom')};self.saved['fixed_over_seen']=v['fixed']
            elif label=='RXLAB':
                self.stage={k:v[k] for k in ('stage','event','gg','fixed','rates','ranges','valid_pr','geom','ctrl','crc','partial','layout','try','dirty','done')}
                if v['event'] in ('fixed-test-restored','partial-test-restored','recovered'):
                    self.completed.append(dict(self.stage,unix=int(t)))
        except (ValueError,KeyError,struct.error):self.bad+=1
    def result(self):
        return dict(latest_gnss=self.last_gnss,stage=self.stage,saved_test=self.saved,finished_tests=self.completed,packets=dict(self.nav),raw_range_frames=self.raw,
                    flagged_numeric_pseudoranges=self.distances,geometry_frames=self.geometries,same_tick=dict(self.matched),solutions_by_nearby_gga=dict(self.samples),
                    latest_tuple=self.latest,max_orbit_channels=self.max_ch,held_reference_comparisons=self.same_reference,comparable_residual_pairs=self.residual_comparisons,
                    changing_residual_pairs=self.moving_residual,incomplete_chunks=self.incomplete+len(self.parts),malformed=self.bad)
def from_ride(data,first=0):
    from raw_gnss import parse,ROW,tick_delta
    if len(data)%ROW.size or not 0<=first<=len(data)//ROW.size:raise ValueError('ride slot boundary')
    rounds,_,counts=parse(data[first*ROW.size:]);report=LabReport()
    for (boot,r),group in rounds.items():
        c=group.context;report.quality.pop(boot,None)
        if c:report.quality[boot]=(c['ms'],c['gga_quality'])
        packets=[(pkt,part) for part,items in group.packets.items() if part in ('sol','gps','glo','clock','ranges','sv-before') for pkt in items]
        for pkt,part in sorted(packets,key=lambda x:tick_delta(x[0]['ms'],r)):
            try:report.packet(boot,r,pkt['ms'],part,bytes.fromhex(pkt['payload_hex']))
            except (ValueError,struct.error):report.bad+=1
    # The NVS trial verdict and USB event lines have separate storage from these flash packets.
    out=report.result()
    for field in ('latest_gnss','stage','saved_test','finished_tests','incomplete_chunks'):del out[field]
    return dict(out,source='badge-flash',from_slot=first,slots=len(data)//ROW.size-first,
                fragment_checks={k:counts[k] for k in ('damaged_slots','incomplete_frames','invalid_fragments','orphan_fragments')})

def main():
    p=argparse.ArgumentParser(description=__doc__);src=p.add_mutually_exclusive_group();src.add_argument('--log',type=Path);src.add_argument('--ride',type=Path,help='private .ride export from the badge');p.add_argument('--from-slot',type=int,default=0,help='start at a previously observed recorder row count');p.add_argument('--start',type=float);p.add_argument('--minutes',type=int);a=p.parse_args()
    if a.ride:
        if a.start is not None or a.minutes is not None:p.error('use --from-slot for badge flash')
        out=from_ride(a.ride.read_bytes(),a.from_slot)
    else:
        if a.from_slot:p.error('use --from-slot with --ride')
        report=LabReport();end=time.time();begin=a.start if a.start is not None else end-60*(60 if a.minutes is None else a.minutes)
        for t,line in records(a.log or Path.home()/'.local/state/lilygo-serial/serial.log',begin,end):report.line(t,line)
        out=report.result()
    print(json.dumps(out,separators=(',',':')))
if __name__=='__main__':main()
