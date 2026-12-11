# SPDX-License-Identifier: GPL-3.0-only
"""Compile dated Swiss calls and an independent monthly weekday profile for offline use."""
import argparse
from collections import defaultdict
from datetime import datetime,time,timedelta
from pathlib import Path
import hashlib
import json
import struct
import zlib
from zoneinfo import ZoneInfo
from bundle import call_flags
from clip import ROOT,day_zero
from pack import records
from corridor import xy

ZONE=ZoneInfo('Europe/Zurich')
HEAD=struct.Struct('<4sIIIQ6HBB')


def typical(mask,season):
    # season groups contain the dates of the complete reference edition only.
    out=bytearray(12)
    for (month,weekday),group in season.items():
        total=len(group);active=sum((mask>>i)&1 for i in group)
        if active>=3 and active*4>=3*total:out[month-1]|=1<<weekday
    return bytes(out)


def compile_editions(older,full,output):
    books=[json.loads(p.read_bytes()) for p in (older,full)]
    sources=hashlib.sha256();dates=[];points={};occ=defaultdict(list);season=defaultdict(list)
    for bi,book in enumerate(books):
        meta=book['meta'];sources.update(bytes.fromhex(meta['source_sha256']))
        if meta['timezone']!='Europe/Zurich':raise ValueError('Swiss calendar requires its source zone')
        base=len(dates)
        for t in book['days']:
            d=datetime.fromtimestamp(t+43200,ZONE).date()
            if dates and d!=dates[-1]+timedelta(days=1):raise ValueError('editions must cover successive days')
            if bi:season[d.month,d.weekday()].append(len(dates))
            dates.append(d)
        for k,v in book['points'].items():points.setdefault(k,v)
        for r in book['runs']:
            calls=tuple((k,a,b,call_flags(pk,dr,ap)) for k,a,b,pk,dr,ap in r['calls'])
            label=' '.join(s for s in (r['line'],r['number']) if s)
            # Keep overlapping duplicates as separate candidates. Join disjoint calendars for identical runs.
            key=(label,r['head'],calls);mask=r['mask']<<base
            if not mask or r['mask']>>len(book['days']):raise ValueError('service mask bounds')
            lane=occ[key]
            for i,existing in enumerate(lane):
                if not existing&mask:lane[i]|=mask;break
            else:lane.append(mask)
    nd=len(dates);stride=(nd+7)//8;strings=bytearray();texts={};calendars={};runs=bytearray();pats={};calls=bytearray()
    anchors=[];ids=sorted(points)
    def text(s):
        if not s or len(s)>31:raise ValueError(f'font field: {s}')
        if s not in texts:texts[s]=len(strings);strings.extend(s.encode('latin1')+b'\0')
        return texts[s]
    for k in ids:
        v=points[k];anchors.append((int(k),v['metres'],*xy(float(v['lon']),float(v['lat'])),text(v['name'])))
    for (label,_,stops),lanes in sorted(occ.items()):
        begin=stops[0][1]
        pat=records('<BBHH',((ids.index(k),flags,a-begin,b-begin) for k,a,b,flags in stops))
        if pat not in pats:pats[pat]=len(calls)//6;calls.extend(pat)
        for mask in lanes:
            calendar=calendars.setdefault(mask,len(calendars))
            runs.extend(struct.pack('<IIHHB',calendar,begin,pats[pat],text(label),len(stops)))
    profiles={m:typical(m,season) for m in calendars}
    table=b''.join(m.to_bytes(stride,'little')+profiles[m] for m in calendars)
    days=records('<II',((day_zero(d),int(d.strftime('%Y%m%d'))) for d in dates))
    first=datetime.fromisoformat(books[0]['meta']['first']).date();until=dates[-1]+timedelta(days=1)
    def midnight(d):return int(datetime.combine(d,time(),ZONE).timestamp())
    rest=HEAD.pack(b'RDT2',0,midnight(first),midnight(until),int.from_bytes(sources.digest()[:8],'little'),
                   nd,len(ids),len(runs)//13,len(calls)//6,len(strings),len(calendars),1,1)[8:]
    body=rest+days+table+records('<IiiiH',anchors)+runs+calls+strings
    tmp=output.with_suffix('.tmp');tmp.write_bytes(b'RDT2'+struct.pack('<I',zlib.crc32(body))+body);tmp.replace(output)
    print(f'{output.stat().st_size} bytes, published {first} to {dates[-1]}, {nd} service dates, {len(runs)//13} runs, '
          f'{len(pats)} call patterns, {len(calendars)} calendars, {sum(any(v) for v in profiles.values())} recurrent calendars',flush=True)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('older',type=Path);p.add_argument('full',type=Path)
    p.add_argument('output',type=Path,default=ROOT/'firmware/atlas_pro/year.bin',nargs='?')
    a=p.parse_args();compile_editions(a.older,a.full,a.output)
