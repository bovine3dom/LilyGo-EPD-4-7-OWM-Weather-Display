#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Summarize receiver signal levels for a completed stationary observation. Read the laptop log only."""
import argparse
import json
from pathlib import Path
import re
import runpy
from statistics import median


def levels(lines, boot, seconds=300):
    active=False; rows={}; first=None
    for _,line in lines:
        if line.startswith('POWER boot='): active=line[11:19]==boot
        if not active or not line.startswith(('RF ms=','RFEDGE ms=')): continue
        d=dict(f.split('=',1) for f in line.split()[1:] if '=' in f)
        ms=int(d['ms'])
        if not 0<=ms<=seconds*1000: continue
        if line.startswith('RFEDGE'):
            if first is None and 1<=int(d['q'])<=5: first=ms
        else: rows[ms]=d
    if not rows: return None  # The archived firmware supplies GGA but has no per-satellite RF log.
    available=[r for r in rows.values() if int(r['groups'],16)]
    fourth=[int(r['fourth']) for r in available if int(r['fourth'])>=0]
    return dict(first_measured_edge_ms=first,reports=len(rows),with_satellite_report=len(available),
                fewer_than_four=sum(int(r['fourth'])<0 for r in available),
                median_fourth_dbhz=median(fourth) if fourth else None,
                median_at_least_25_dbhz=median(int(r['ge25']) for r in available) if available else None,
                usb=sorted({int(r['usb']) for r in rows.values()}),frontlight=sorted({int(r['light']) for r in rows.values()}),
                frames_first=int(rows[min(rows)]['frames']),frames_last=int(rows[max(rows)]['frames']))


def main():
    a=argparse.ArgumentParser(description=__doc__);a.add_argument('campaign');a.add_argument('arm',choices=('old1','current','old2'));v=a.parse_args()
    if not re.fullmatch('[A-Za-z0-9][A-Za-z0-9_-]{0,48}',v.campaign):a.error('Supply a campaign ID')
    home=Path.home();state=home/'.local/state';flash=state/'lilygo-flash'
    try: from gnss_ab import records
    except ModuleNotFoundError: records=runpy.run_path(str(home/'.local/bin/lilygo-gnss-ab.py'))['records']
    arm=json.loads((flash/'experiments'/v.campaign/(v.arm+'.json')).read_text())
    start=json.loads((flash/'incoming'/(v.campaign+'-'+v.arm)/'status.json').read_text())['finished']
    print(json.dumps(levels(records(state/'lilygo-serial/serial.log',start-3,start+330),arm['boot']),indent=2))


if __name__=='__main__': main()
