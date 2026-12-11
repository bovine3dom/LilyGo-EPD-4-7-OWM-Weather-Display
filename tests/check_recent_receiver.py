#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check receiver-only reporting across frame boundaries, short signal losses and a restart."""
from pathlib import Path
import struct
import sys
import tempfile
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from recent_receiver import records,summary


def rf(ms,q=1):return f'RF ms={ms} q={q} used=5 dim=3 rmc=A mode=A ge25=0 fourth=15\r\n'

def check(path):
    with path.open('wb') as f:
        f.write(b'LGS1')
        def emit(s,data):f.write(struct.pack('<QH',1000*s,len(data))+data.encode())
        emit(2,rf(50));emit(4,'RFBOOT ms=1\r\n');emit(6,rf(5000,6));r=rf(10000);emit(11,r[:10]);emit(11,r[10:])
        emit(16,rf(15000));emit(18,'RFEDGE ms=17000 q=0 used=0\n');emit(21,rf(20000));emit(26,rf(25000));emit(31,rf(30000))
        emit(32,'MAP latitude=12345678\nRF fields=missing\n');emit(33,'RXNAV part=ranges result=timeout values=0,0,0,0\nRXRAW part=gps\nRXNAV ms=32000 part=gps result=ok values=7,5,7,0,4,3\n')
        f.write(struct.pack('<QH',34000,50)+b'partial')
    r=summary(records(path,3),34);assert r['rf_samples']==6 and r['fixed_samples']==5 and r['first_fix']['utc'].endswith('11Z')
    assert r['latest']['utc'].endswith('31Z') and [t[-1] for t in r['longest_sampled_fix_spans_utc_s']]==[10,5]
    assert r['nav']['ranges']['results']=={'timeout':1} and r['raw_packets']=={'gps':1} and '12345678' not in str(r)
    assert r['channel_counts_by_nearby_gga_quality']['gps']['1']=={'reports':1,'two_ranges_with_orbits':1,'max_ranges_with_orbits':3}
    assert summary(records(path,35),35)['rf_samples']==0
    assert summary(records(path,3,end=11),11)['rf_samples']==2
    timeout=lambda t:(t,f'RXNAV ms={t} part=ranges result=timeout ack=1 values=0,0,0,0')
    stable=[(t,rf(t)) for t in (5000,10000,15000,20000)]
    assert summary(stable+[timeout(12000),timeout(23000)],35)['range_timeouts']=={'acknowledged':2,'bracketed_by_measured_fix':1}
    edges=[(8000,'RFEDGE ms=8000 q=0 used=0'),(9000,'RFEDGE ms=9000 q=1 used=5')]
    assert summary(stable+edges+[timeout(12000)],35)['range_timeouts']['bracketed_by_measured_fix']==0
    rows=[(50,rf(50100)),(51,rf(50,0))];assert summary(rows,52)['fixed_samples']==0

if __name__=='__main__':
    with tempfile.TemporaryDirectory() as t:check(Path(t)/'private.log')
    print('Receiver evidence and framed log checks passed')
