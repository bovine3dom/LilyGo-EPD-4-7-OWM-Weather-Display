#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Read one complete CODECBENCH run. Check the tile identifiers and stream lengths against the host fixtures."""
import argparse
import json
from pathlib import Path
import sys

CODECS=('installed_deflate','libdeflate12','zstd3','zstd19','lz4hc12')


def report(lines,samples):
    start=None;end=None;groups={};seen=set()
    for line in lines:
        fields=line.split()
        if not fields or fields[0] not in ('CODECTIME','CODECBENCH'):continue
        d=dict(s.split('=',1) for s in fields if '=' in s)
        if fields[:2]==['CODECBENCH','begin'] and start is None:
            start=dict(cpu_mhz=int(d['cpu_mhz']),zstd_context_psram=int(d['zstd_context_psram']),output_psram=int(d['output_psram']),trials=int(d['trials']),cookie=d['cookie'],largest_free_psram=int(d['largest_psram']),scratch=d['scratch']);continue
        if start is None or end is not None:raise ValueError('Multiple or incomplete bench runs')
        if fields[:2]==['CODECBENCH','done']:
            end=int(d['checked']);continue
        if fields[0]!='CODECTIME':raise ValueError('Decoder did not finish: '+' '.join(fields[:2]))
        c,v,tile,raw,size,first,median,p95=(int(d[k]) for k in ('case','codec','tile','raw','bytes','first_us','median_us','p95_us'))
        if not 0<=c<len(samples) or not 0<=v<len(CODECS) or (c,v) in seen:raise ValueError('Unexpected or repeated case')
        s=samples[c];seen.add((c,v))
        if (tile,raw,size)!=(s['index'],s['raw'],s['spans'][v][1]) or not 0<median<=p95 or first<=0:raise ValueError('Fixture or time mismatch')
        group=groups.setdefault(s['group'],dict(tile=tile,raw_bytes=raw,codecs={}))
        group['codecs'][CODECS[v]]=dict(bytes=size,first_us=first,median_us=median,p95_us=p95)
    if start is None or len(seen)!=len(samples)*len(CODECS) or end!=len(seen)*(1+start['trials']):raise ValueError('Incomplete measurements')
    return dict(**start,checked_decodes=end,groups=groups)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('fixtures',type=Path,help='samples.json from host encoder trial');a=p.parse_args()
    print(json.dumps(report(sys.stdin,json.loads(a.fixtures.read_bytes())),indent=2))
