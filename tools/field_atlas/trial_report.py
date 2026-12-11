#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Read the last complete BT2 export. Keep interrupted stages out of power comparisons."""
import argparse
from dataclasses import dataclass, field
import re
import sys

@dataclass
class Stage:
    label: str
    sealed: bool
    v: dict
    samples: int = 0

@dataclass
class Snapshot:
    run: str
    total: int
    closed: bool
    stages: list = field(default_factory=list)

def parse(lines):
    last = pending = nap = sleep = None
    for line in lines:
        if 'BT2 ' not in line:
            continue
        row = line.split('BT2 ', 1)[1].strip()
        head = re.fullmatch(r'begin id=([a-f0-9]{8}) version=1 steps=(\d+) closed=([01])', row)
        if head:
            pending = Snapshot(head[1], int(head[2]), head[3]=='1')
        elif row.startswith('end') and pending:
            end=re.fullmatch(r'end(?: rows=(\d+) samples=(\d+))?',row)
            if (end and (not end[1] or int(end[1])==len(pending.stages) and int(end[2])==sum(s.samples for s in pending.stages))
                and (not pending.closed or len(pending.stages)==pending.total and all(s.sealed for s in pending.stages))):
                last=pending
            pending=None
        elif row.startswith(('nap_checkpoint ', 'sleep ')):
            words = dict(re.findall(r'(\w+)=(\w+)', row))
            try:
                run = words['id']
                if not re.fullmatch('[a-f0-9]{8}',run):continue
                if row.startswith('sleep '):
                    sleep = (run, int(words['ms']), int(words['before_mAh']), int(words['after_mAh']))
                else:
                    nap = (run, int(words['ms']), int(words['before_mAh']), int(words['latest_mAh']))
            except (KeyError, ValueError):
                continue
        elif pending and row.startswith('step='):
            item = re.fullmatch(r'step=(\d+) load=(.+?) sealed=([01]) (.+)',row)
            if not item or int(item[1]) != len(pending.stages)+1 or int(item[1])>pending.total or (pending.stages and not pending.stages[-1].sealed):
                pending = None
                continue
            v = {k:int(n) for k,n in re.findall(r'(\w+)=(-?\d+)', item[4])}
            if not {'skip','ms','uWms','frames','paints','bases','draw_ms','clears','reads4k','fixes'}<=v.keys():
                pending = None
                continue
            pending.stages.append(Stage(item[2],item[3]=='1',v))
        elif pending and row.startswith('sample='):
            if pending.stages and re.fullmatch(rf'sample={len(pending.stages)},\d+,\d+,-?\d+,\d+',row):
                pending.stages[-1].samples += 1
            else:
                pending = None
    return last, nap, sleep

def usable(s):
    v=s.v
    return s.sealed and v['skip']==0 and 30000<=v['ms']<=45000 and 0<=v['uWms']<=12000000*v['ms']

def mean(rows):
    return sum(s.v['uWms'] for s in rows)/sum(s.v['ms'] for s in rows)/1000

def deltas(stages):
    # Compare against nearby repeated controls. Never borrow a control from a different run.
    pairs=[('Near / 10 Hz','Near / 2 Hz'),('Wide / 10 Hz','Wide / 2 Hz'),
           ('Near / 10 Hz','Wide / 10 Hz'),('Near / 25 Hz','Near / 10 Hz'),('Wide / 25 Hz','Wide / 10 Hz'),
           ('Near / 10 Hz','Draw in RAM / 10 Hz'),('Pan / 10 s','Near / 10 Hz'),
           ('Wide pan / 10 s','Wide / 10 Hz'),('Clear / 15 s','Near / 10 Hz'),
           ('LoRa RX + GPS rail','GPS + radio rail'),('SD idle','GPS + radio rail'),('SD reads','SD idle')]
    pairs += [(label,'Parked') for label in ('GPS + radio rail','Wi-Fi listen','Bluetooth LE scan','Frontlight low',
              'Frontlight medium','Frontlight high','CPU at 80 MHz','Touch asleep','Rail filter replay','Panel supply off','Timetable search')]
    for test,ref in pairs:
        obs=[]; weights=[]
        for i,s in enumerate(stages):
            if s.label!=test or not usable(s):continue
            base=[(j,b) for j,b in enumerate(stages) if b.label==ref and usable(b)
                  and (test!='LoRa RX + GPS rail' or b.v.get('sx')==s.v.get('sx')==0)
                  and (test not in ('SD idle','SD reads') or b.v.get('sx')==s.v.get('sx'))]
            left=[p for p in base if p[0]<i];right=[p for p in base if p[0]>i]
            if not base:continue
            if left and right:
                a,x=left[-1];b,y=right[0];control=((b-i)*mean([x])+(i-a)*mean([y]))/(b-a)
            else:
                control=mean([(left[-1] if left else right[0])[1]])
            obs.append(mean([s])-control);weights.append(s.v['ms'])
        if obs:
            yield test,ref,sum(x*w for x,w in zip(obs,weights))/sum(weights),len(obs)

def render(lines):
    snap,nap,sleep=parse(lines)
    if snap is None and nap is None and sleep is None:raise ValueError('Supply the complete serial export from the battery test (b).')
    if snap:
        sealed=sum(s.sealed for s in snap.stages)
        print(f'Run {snap.run}: {sealed}/{snap.total} awake stages saved; '+('sleep complete.' if snap.closed else 'open.'))
        print(' #   seconds   mean_mW   frames paints bases clears draw_ms  samples   load')
        for i,s in enumerate(snap.stages,1):
            v=s.v; status=f'{mean([s]):8.1f}' if usable(s) else ('skip '+str(v['skip']) if v['skip'] else 'partial')
            print(f"{i:2}  {v['ms']/1000:8.1f} {status:>9} {v['frames']:8} {v['paints']:6} {v['bases']:5} {v['clears']:6} {v['draw_ms']:7} {s.samples:8}   {s.label}")
            if s.label in ('GPS + radio rail','LoRa RX + GPS rail','SD idle','SD reads'):
                print(f"     Receiver: {v.get('nmea',0)} valid sentences, {v.get('gps_fixes',0)} fix reports, first fix at {v.get('first_fix_s',-1)} s (-1: pending), SX status {v.get('sx','?')}.")
            if v.get('reads4k') or v.get('queries') or v.get('fixes'):
                print(f"     Whole stage: {v['reads4k']} card reads, {v.get('queries',0)} timetable searches, {v['fixes']} synthetic fixes.")
        print('Whole-badge differences in mW (test minus reference; repeats weighted by accepted time):')
        for test,ref,d,n in deltas(snap.stages):
            print(f'  {test} minus {ref}: {d:+.1f} mW ({n} pass'+('es)' if n!=1 else ')'))
    if sleep:
        run,ms,a,b=sleep
        if 5400000<=ms<5460000 and 0<=b<=a<65535:
            reading=f'{(a-b)*3600000/ms:.1f} mA mean' if a-b>=2 else 'below useful gauge resolution'
            print(f'Sleep {run}: {ms/60000:.1f} min; {a-b} mAh; {reading}.')
    if nap and (not sleep or nap[0]!=sleep[0]):
        run,ms,a,b=nap
        print(f'Sleep checkpoint {run}: {ms/60000:.1f} min, {a} to {b} mAh. End of sleep unverified.')

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('file',nargs='?',type=argparse.FileType('r'),default=sys.stdin)
    args=parser.parse_args()
    try:render(args.file)
    except ValueError as e:parser.exit(2,str(e)+'\n')
