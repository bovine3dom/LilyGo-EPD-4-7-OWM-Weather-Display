# SPDX-License-Identifier: GPL-3.0-only
"""Compile checked GTFS Binary runs into a seekable table for the S3 flash map."""
import argparse
import hashlib
import struct
import zlib
from datetime import date, datetime, time, timedelta
from pathlib import Path
from zoneinfo import ZoneInfo
from bundle import load, sections
from clip import ROOT, ZONE
from pack import Atlas, records

EXAMPLE = ROOT/'examples/field-atlas/zurich-chur'
HEADER = struct.Struct('<4sIIIQ5H')
ZONE = ZoneInfo(ZONE)


def compile_table(folders, atlas, out):
    days = {}; sets = []; stations = {}; sources = hashlib.sha256(); ranges = []
    for folder in folders:
        idx = folder/'ride.idx'; gtb = folder/'raw.gtb'
        book = load(gtb, idx); m = book['meta']
        sources.update(hashlib.sha256(idx.read_bytes()).digest())
        ranges.append(tuple(date.fromisoformat(m[k]) for k in ('first','last')))
        for id_, chain, lat, lon, name in struct.iter_unpack('<IiiiH', sections(idx)[b'STAT']):
            point = (chain, lat, lon, book['names'][id_])
            if stations.setdefault(id_, point) != point: raise ValueError(f'anchor changed: {id_}')
        for i, utc in enumerate(book['days']):
            service = datetime.fromtimestamp(utc+43200, ZONE).strftime('%Y%m%d')
            rank = (m['feed'], m['first'])
            if m['feed_span'][0] <= service <= m['feed_span'][1] and (utc not in days or rank > days[utc][0]):
                days[utc] = (rank, len(sets), i, int(service))
        sets.append(book)
    ranges.sort()
    if any(b[0] != a[1]+timedelta(days=1) for a,b in zip(ranges,ranges[1:])): raise ValueError('calendar gap')
    zeroes = sorted(days); ids = sorted(stations)
    if len(days)>32 or len(ids)>48: raise ValueError('pilot capacity')
    strings = bytearray(); strings_at = {}; pats = {}; calls = bytearray(); runs = bytearray()
    def text(s):
        s = s.strip()
        if not s or len(s)>31 or any(ord(c) not in range(32,127) and c not in 'ÄÖÜäöüéè' for c in s):
            raise ValueError(f'display label: {s}')
        if s not in strings_at:
            strings_at[s] = len(strings); strings.extend(s.encode('latin1')+b'\0')
        return strings_at[s]
    lon0,lat0,mx,my = struct.unpack('<4d', Atlas(atlas).parts['PROJ'])
    anchors = []
    for k in ids:
        s,lat,lon,name = stations[k]
        anchors.append((k,s,round((lon/1e6-lon0)*mx),round((lat/1e6-lat0)*my),text(name)))
    for j,book in enumerate(sets):
        for _,r in sorted(book['runs'].items()):
            mask = sum(1<<d for d,utc in enumerate(zeroes) if days[utc][1]==j and r['mask']&(1<<days[utc][2]))
            if not mask: continue
            begin = r['calls'][0][1]
            pat = records('<BBHH', ((ids.index(k),flags,arr-begin,dep-begin) for k,arr,dep,flags in r['calls']))
            if pat not in pats: pats[pat] = len(calls)//6; calls.extend(pat)
            label = ' '.join(v for v in (r['line'],r['number']) if v)
            runs.extend(struct.pack('<IIHHB',mask,begin,pats[pat],text(label),len(r['calls'])))
    def midnight(d): return int(datetime.combine(d,time(),ZONE).timestamp())
    body = records('<II',((u,days[u][3]) for u in zeroes))+records('<IiiiH',anchors)+runs+calls+strings
    header = HEADER.pack(b'RDT1',0,midnight(ranges[0][0]),midnight(ranges[-1][1]+timedelta(days=1)),
                         int.from_bytes(sources.digest()[:8],'little'),len(zeroes),len(ids),len(runs)//13,len(calls)//6,len(strings))
    header = header[:4] + struct.pack('<I', zlib.crc32(header[8:]+body)) + header[8:]
    out.write_bytes(header+body)
    print(f'{out}: {out.stat().st_size} B, {len(ids)} stations, {len(runs)//13} runs, {len(pats)} patterns, {len(zeroes)} service days')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('folders',type=Path,nargs='+')
    p.add_argument('--atlas',type=Path,default=EXAMPLE/'trip.atlas')
    p.add_argument('--output',type=Path,default=EXAMPLE/'rides/corridor.rdt')
    a = p.parse_args(); compile_table(a.folders,a.atlas,a.output)
