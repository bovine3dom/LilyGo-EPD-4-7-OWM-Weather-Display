#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Summarize GPS acquisition evidence from a ride export or a bounded window of the laptop log."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import struct
import time

U32=2**32-1
PARTS=('identity','orbits','gps','glo','hardware','clock','pv','sol','sv-before','ranges','sv-after','gps-eph','glo-eph')
RESULTS=('ok','timeout','nack','layout')
COLUMNS={
    'identity':('constellation_mask',),
    'orbits':('position_state','gps_valid','glo_valid','bds_valid','gps_expired','glo_expired'),
    'gps':('listed','used','signal','at_least_25','valid_range','range_with_orbit_prediction'),
    'hardware':('antenna_code','gain_if0','noise_if0'),
}
COLUMNS['glo']=COLUMNS['gps']
COLUMNS.update(clock=(),pv=('position_state','velocity_state','used'),sol=('position_state','velocity_state','used'),
               ranges=('channels','valid_ranges','valid_gps_ranges','receiver_flags'))
for key in ('sv-before','sv-after'):COLUMNS[key]=('satellites',)
for key in ('gps-eph','glo-eph'):COLUMNS[key]=()


class Window:
    def __init__(self):
        self.rf=Counter();self.nav=defaultdict(Counter);self.values=defaultdict(dict)
        self.last=self.start=None;self.longest=0;self.cn_max=None;self.good_max=None
        self.bad_delta=self.serial_pairs=0;self.last_bad=None;self.segments=0;self.gaps=0
        self.strong=False;self.strong_nav=defaultdict(Counter);self.strong_values=defaultdict(dict)
        self.quality=None;self.states=Counter();self.states_by_gga=defaultdict(Counter)
        self.first_clock=self.last_clock=self.clock_anchor=None;self.clock_pairs=self.clock_drops=0

    def boundary(self):
        self.last=self.start=self.last_bad=self.quality=self.clock_anchor=None;self.strong=False

    def radio(self,ms,quality,listed,cn,good,groups):
        if self.last==ms:return
        if self.last is None:self.segments+=1
        elif ((ms-self.last)&U32)>16000:self.start=None;self.gaps+=1;self.segments+=1
        self.last=ms;self.quality=quality;self.rf['samples']+=1
        if 1<=quality<=5:self.rf['measured_fix']+=1
        elif quality==0:self.rf['no_fix']+=1
        elif quality==6:self.rf['receiver_estimate']+=1
        else:self.rf['other_or_unknown_quality']+=1
        known=groups and 0<=good<=cn<=listed<255
        if known:
            self.rf['signal_reports']+=1;self.cn_max=max(cn,self.cn_max or 0);self.good_max=max(good,self.good_max or 0)
        self.strong=bool(known and quality==0 and good>=4)
        if self.strong:
            self.rf['four_signals_at_25_without_fix']+=1
            if self.start is None:self.start=ms
            self.longest=max(self.longest,(ms-self.start)&U32)
        else:self.start=None

    def orbit(self,ms,clock,state,quality):
        if not 0<=state<=8:return
        self.states[state]+=1
        if quality is not None and 0<=quality<=8:self.states_by_gga[quality][state]+=1
        if not 0<=clock<U32:return  # 0xffffffff is the missing-clock sentinel
        if self.clock_anchor is not None:
            badge0,rx0=self.clock_anchor
            elapsed=(ms-badge0)&U32
            if 0<elapsed<=900000:
                self.clock_pairs+=1
                # Both 32-bit clocks can wrap. Allow for the timing of the reply and the UART.
                if clock<rx0 and abs(((clock-rx0)&U32)-elapsed)>10000:self.clock_drops+=1
        self.clock_anchor=ms,clock
        self.last_clock=dict(badge_ms=ms,receiver_ms=clock)
        if self.first_clock is None:self.first_clock=self.last_clock

    def observation(self,part,result,ack,vals,strong,ms,clock,quality):
        if part not in COLUMNS or result not in RESULTS or len(vals)!=6:return
        def add(counts,values):
            counts[part][result]+=1
            if not ack:counts[part]['without_ack']+=1
            if result!='ok':return
            for key,v in zip(COLUMNS[part],vals):
                if v<0:continue
                bucket=values[part].setdefault(key,dict(min=v,max=v,last=v))
                bucket.update(min=min(v,bucket['min']),max=max(v,bucket['max']),last=v)
        add(self.nav,self.values)
        if strong:add(self.strong_nav,self.strong_values)
        if part=='orbits' and result=='ok':self.orbit(ms,clock,vals[0],quality)

    def output(self):
        return dict(radio=dict(self.rf),max_signals=self.cn_max,max_at_least_25=self.good_max,
                    longest_observed_four_at_25_without_fix_s=self.longest/1000,
                    radio_segments=self.segments,radio_gaps_over_16s=self.gaps,
                    serial_checksum_error_increases=self.bad_delta if self.serial_pairs else None,
                    survey=dict(self.nav),measurements=dict(self.values),position_states=dict(self.states),
                    position_states_by_nearby_gga_quality=dict(self.states_by_gga),
                    receiver_uptime=dict(first=self.first_clock,last=self.last_clock,short_pairs=self.clock_pairs,
                                         observed_drops=self.clock_drops if self.clock_pairs else None),
                    four_at_25_without_fix=dict(survey=dict(self.strong_nav),measurements=dict(self.strong_values)))


def ride(path):
    from decode_flight import slots
    w=Window();boot=None
    for r in slots(path.read_bytes()):
        if r is None or boot!=r.boot or r.kind==3:w.boundary()
        if r is None:continue
        boot=r.boot
        if r.kind==2:w.radio(r.ms,r.quality,r.listed,r.signals,r.good_signals,r.systems)
        if r.kind==9:
            part=r.flags&15;result=r.flags>>4&7
            if part<len(PARTS) and result<len(RESULTS):
                w.observation(PARTS[part],RESULTS[result],bool(r.flags&128),
                    (r.x_m,r.y_m,r.measured_chain_or_unused_m,r.prior_chain_m,r.measured_dmps,r.scheduled_dmps),
                    r.quality==0 and r.systems and 4<=r.good_signals<=r.signals<=r.listed<255,
                    r.ms,r.receiver_tod_ms,r.quality)
    return w.output()


def lines(paths,start,end):
    """Follow complete framed records across normal log rotation and split USB lines."""
    pending=b''
    for path in paths:
        if not path.is_file():continue
        with path.open('rb') as f:
            if f.read(4)!=b'LGS1':raise ValueError(f'Unknown serial log: {path}')
            while len(head:=f.read(10))==10:
                ms,n=struct.unpack('<QH',head);chunk=f.read(n)
                if len(chunk)!=n:pending=b'';break
                stamp=ms/1000
                if not start<=stamp<=end:pending=b'';continue
                *complete,pending=(pending+chunk).split(b'\n')
                for s in complete:yield stamp,s.rstrip(b'\r').decode('ascii','replace')
                if len(pending)>4096:pending=b''


def serial(source):
    w=Window();boot=None;first=last=None;boots=set();gga=fixes=None;more_gga=more_fixes=0
    panel=None;idle_ms=longest_idle=panel_samples=0
    for t,s in source:
        if not s.startswith(('POWER boot=','RF ms=','RXNAV ','GNSS baud=')):continue
        d=dict(f.split('=',1) for f in s.split()[1:] if '=' in f)
        try:
            if s.startswith('POWER'):
                if boot!=d['boot']:
                    w.boundary();gga=fixes=panel=None;idle_ms=0;boot=d['boot'];boots.add(boot)
            elif s.startswith('RF '):
                ms=int(d['ms']);q=int(d['q'])
                if w.last==ms:continue
                w.radio(ms,q,int(d['listed']),int(d['cn']),int(d['ge25']),int(d['groups'],16))
                if 'frames' in d and 'light' in d:
                    frames=int(d['frames']);off=d['light']=='0' and q==0;panel_samples+=1
                    span=(ms-panel[0])&U32 if panel else 0
                    idle_ms=idle_ms+span if panel and off and panel[2] and frames==panel[1] and span<=16000 else 0
                    longest_idle=max(idle_ms,longest_idle);panel=ms,frames,off
                else:panel=None;idle_ms=0
                if first is None:first=t
                last=t
            elif s.startswith('RXNAV'):
                ms=int(d['ms']);near=w.last is not None and ((ms-w.last)&U32)<=5500
                w.observation(d['part'],d['result'],int(d['ack']),list(map(int,d['values'].split(','))),
                              near and w.strong,ms,int(d.get('rx_ms',U32)),w.quality if near else None)
            else:
                bad=int(d['bad']);g=int(d['gga']);f=int(d['fix'])
                if gga is not None and g>=gga and f>=fixes and w.last_bad is not None and bad>=w.last_bad:
                    w.serial_pairs+=1;w.bad_delta+=bad-w.last_bad;more_gga+=g-gga;more_fixes+=f-fixes
                gga,fixes,w.last_bad=g,f,bad
        except (ValueError,KeyError):continue  # a partial line at a log boundary
    return dict(**w.output(),boot_markers=len(boots),elapsed_between_first_and_last_rf_s=None if first is None else round(last-first,1),
                gga_counter_increases=more_gga if w.serial_pairs else None,accepted_fix_counter_increases=more_fixes if w.serial_pairs else None,
                unchanged_panel_light_off_no_fix_s=longest_idle/1000 if panel_samples>=2 else None)


def main():
    p=argparse.ArgumentParser(description=__doc__);src=p.add_mutually_exclusive_group(required=True)
    src.add_argument('--ride',type=Path);src.add_argument('--serial-log',type=Path)
    p.add_argument('--start',type=float,default=0,help='first laptop Unix timestamp');p.add_argument('--end',type=float,help='last laptop Unix timestamp')
    a=p.parse_args()
    if a.ride and (a.start or a.end is not None):p.error('Time bounds apply to the laptop log.')
    if a.ride:out=ride(a.ride)
    else:
        end=a.end if a.end is not None else time.time()
        if end<a.start or not a.serial_log.is_file():p.error('Supply a laptop serial log and an ordered time window.')
        out=serial(lines([a.serial_log.with_suffix('.log.1'),a.serial_log],a.start,end))
    print(json.dumps(out,indent=2,allow_nan=False))

if __name__=='__main__':main()
