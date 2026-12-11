# SPDX-License-Identifier: GPL-3.0-only
"""Build and check upstream GTFS Binary plus a small ride-identification index."""
import argparse
import hashlib
import json
import struct
import zlib
from datetime import date, timedelta
from pathlib import Path
from clip import day_zero, ZONE
from pack import write, records, HEADER, DIR

RUN = struct.Struct('<IHHH')  # day mask, public train number, headsign, call corrections template
CORR = struct.Struct('<HB')   # scheduled departure minus arrival, flags plus the 0..4 discarded seconds


def call_flags(pk,dr,ap):
    return ap | ((pk==1 and dr==1)<<1) | ((pk in (2,3) or dr in (2,3))<<2)


def digest(path):
    with path.open('rb') as f: return hashlib.file_digest(f,'sha256').hexdigest()


def make_index(path,data,files):
    strings=bytearray(); strings_at={}; templates={}; offsets=[]; corr=bytearray(); trips=bytearray()
    def text(s):
        if s not in strings_at:
            strings_at[s]=len(strings);strings.extend(s.encode()+b'\0')
        return strings_at[s]
    for i,r in enumerate(data['runs']):
        if r['id']!=f't{i:05d}':raise ValueError('dense trip ID order')
        key=b''.join(CORR.pack(dep-arr,(dep%5) | (call_flags(pk,dr,ap)<<3)) for _,arr,dep,pk,dr,ap in r['calls'])
        if key not in templates:
            templates[key]=len(templates);offsets.append(len(corr));corr.extend(key)
        trips.extend(RUN.pack(r['mask'],text(r['number']),text(r['head']),templates[key]))
    offsets.append(len(corr)); m=dict(data['meta'],index_version=1,gtb_sha256=[digest(f) for f in files])
    write(path,dict(META=json.dumps(m,ensure_ascii=False,separators=(',',':')).encode(),DAY0=records('<q',((v,) for v in data['days'])),
                    STAT=records('<IiiiH',[(int(k),v['metres'],round(float(v['lat'])*1e6),round(float(v['lon'])*1e6),text(v['name'])) for k,v in sorted(data['points'].items())]),TRIP=trips,STRS=strings,
                    PIDX=records('<I',((i,) for i in offsets)),CALL=corr))


def sections(path):
    raw=path.read_bytes(); magic,v,n=HEADER.unpack_from(raw)
    if (magic,v)!=(b'FATL',1) or n!=7:raise ValueError('unknown ride index')
    pos=HEADER.size+n*DIR.size; parts={}
    for i in range(n):
        tag,off,size,crc=DIR.unpack_from(raw,HEADER.size+i*DIR.size);buf=raw[off:off+size]
        if tag in parts or pos!=off or size!=len(buf) or zlib.crc32(buf)!=crc:raise ValueError('ride index checksum or bounds')
        parts[tag]=buf;pos+=size
    if pos!=len(raw):raise ValueError('ride index size')
    return parts


def load(gtb,index):
    from gtfs_binary.helpers import decoding as dec, g
    from gtfs_binary.helpers.readers import read_footer, read_block, read_data, read_message
    parts=sections(index);meta=json.loads(parts[b'META'])
    if meta['index_version']!=1 or digest(gtb) not in meta['gtb_sha256']:raise ValueError('timetable and index belong to different builds')
    source=list(RUN.iter_unpack(parts[b'TRIP'])); offset=[n for n, in struct.iter_unpack('<I',parts[b'PIDX'])]; strings=parts[b'STRS']
    def txt(i):return strings[i:strings.index(0,i)].decode()
    anchors={k:(s,lat,lon,txt(name)) for k,s,lat,lon,name in struct.iter_unpack('<IiiiH',parts[b'STAT'])}
    chains={k:v[0] for k,v in anchors.items()};days=[v for v, in struct.iter_unpack('<q',parts[b'DAY0'])]
    runs={};keys=[];names={};sizes=[]
    with gtb.open('rb') as f:
        foot=read_footer(f);blocks={b.block:b for b in foot.blocks}
        if foot.version!=1:raise ValueError('unknown GTFS Binary schema')
        s=blocks[g.Block.B_STOPS];sm=read_block(f,g.StopMetadata(),s);pos=s.offset+s.length
        for length,count in zip(sm.chunk_lengths,sm.chunk_stop_counts,strict=True):
            buf=read_data(f,pos,abs(length),length>0);pos+=abs(length)
            ids,j=dec.unpack_strings(buf,0,count);_,j=dec.unpack_strings(buf,j,count);ns,j=dec.unpack_strings(buf,j,count)
            keys.extend(map(int,ids));names.update(zip(map(int,ids),ns))
        b=blocks[g.Block.B_ROUTES];rm=read_block(f,g.RouteMetadata(),b);pos=b.offset+b.length
        for length in rm.route_lengths:
            route=read_message(f,g.Route(),pos,length,foot.compressed);pos+=length;sizes.append(length)
            for it in route.itineraries:
                count=len(it.service_ids);stops=[keys[k] for k in it.stop_ids];span=len(stops)-1;buf=it.trips
                start,p=dec.unpack_uints_delta(buf,0,count);deltas,p=dec.unpack_sints_rle(buf,p,count*span);ids,p=dec.unpack_strings_common(buf,p,count)
                for i,t in enumerate(ids):
                    num=int(t[1:]); mask,no,dest,pat=source[num]
                    corr=list(CORR.iter_unpack(parts[b'CALL'][offset[pat]:offset[pat+1]]));at=start[i];calls=[]
                    if len(corr)!=len(stops) or t!=f't{num:05d}' or t in runs:raise ValueError('trip index mismatch')
                    for j,k in enumerate(stops):
                        if j:at+=it.departure_deltas[j-1]+deltas[(j-1)*count+i]
                        before,flag=corr[j];dep=at*5+(flag&7);calls.append((k,dep-before,dep,flag>>3))
                    runs[t]=dict(line=route.short_name or route.desc,number=txt(no),head=txt(dest),mask=mask,calls=calls)
    if len(runs)!=len(source) or {k:v[3] for k,v in anchors.items()}!=names:raise ValueError('missing trips or anchors')
    return dict(meta=meta,days=days,chains=chains,names=names,runs=runs,max_route_block_bytes=max(sizes))


def build(folder):
    from gtfs_binary.pack import pack
    from match import example
    data=json.loads((folder/'oracle.json').read_text());m=data['meta'];files=[]
    d=date.fromisoformat(m['first']);feed_date=date.fromisoformat(m['feed'])
    for name,compact in [('raw.gtb',False),('zstd.gtb',True)]:
        path=folder/name;files.append(path);pack(str(folder/'corridor.zip'),str(path),compress=compact,
            base_date=(d-timedelta(days=1)).isoformat(),feed_date=feed_date)
    idx=folder/'ride.idx';make_index(idx,data,files)
    report=dict(m,anchors=len(data['points']),runs=len(data['runs']),calls=sum(len(r['calls']) for r in data['runs']),
                matched_routes=len({r['rid'] for r in data['runs']}),civil_days=len(data['days'])-1,
                trips_on_first_day=sum(bool(r['mask']&2) for r in data['runs']),source_url=m['source'],index_bytes=idx.stat().st_size)
    for p in files:
        decoded=load(p,idx);count=0
        for r in data['runs']:
            got=decoded['runs'][r['id']];calls=[(int(k),a,b,call_flags(pk,dr,ap)) for k,a,b,pk,dr,ap in r['calls']]
            if got!={k:r[k] for k in ('line','number','head','mask')}|{'calls':calls}:raise ValueError(f"round-trip mismatch {r['id']}")
            count+=len(calls)
        report[p.stem]=dict(gtb_bytes=p.stat().st_size,including_index=p.stat().st_size+idx.stat().st_size,
                            largest_route_block=decoded['max_route_block_bytes'],verified_calls=count)
    report['replay']=example(decoded,d)
    (folder/'report.json').write_text(json.dumps(report,indent=2,ensure_ascii=False)+'\n');print(json.dumps(report,indent=2,ensure_ascii=False))

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('folder',type=Path);build(p.parse_args().folder)
