#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Make a paged regional station and timetable file. Dates are inclusive UTC observation dates."""
import argparse
from collections import defaultdict
from contextlib import ExitStack
from external_rows import DiskTable, Postings
import csv
from datetime import date,timedelta
import gzip
import json
from pathlib import Path
import struct
import tempfile
import time
from zlib import crc32
from nearby_extract import inside

PAGE=4096
CARD_LIMIT=1<<30
PAYLOAD=4080
STEP=5000                         # hundred-thousandths of a degree
HEAD=struct.Struct('<4sHH32s4i2i3I3i4I')
DESC=struct.Struct('<IIHH')         # first page, number of rows, row bytes, rows per page
PG=struct.Struct('<4sIHH')           # type, physical page, table index, valid rows
U=struct.Struct('<I');PT=struct.Struct('<iiI');SITE=struct.Struct('<6I')
POST=struct.Struct('<IIIHH');RUN=struct.Struct('<IIIHHHH');CALL=struct.Struct('<IIIIB3x')
NO=0xffffffff
EPOCH=date(1970,1,1)
WEEK=('monday','tuesday','wednesday','thursday','friday','saturday','sunday')

def utcday(d):return (d-EPOCH).days
def gtdate(s):return date.fromisoformat(s[:4]+'-'+s[4:6]+'-'+s[6:]) if len(s)==8 else date.fromisoformat(s)
def masks(src,services,first,n):
    if not 1<=n<=1024:raise ValueError('Choose an edition window of at most 1024 days including night trips')
    result={s:0 for s in services};dates={(EPOCH+timedelta(days=first+i)).strftime('%Y%m%d'):i for i in range(n)}
    bs=[0]*7
    for i in range(n):bs[(first+i+3)%7]|=1<<i # 1970-01-01 was Thursday
    path=src/'calendar.txt'
    if not path.exists() and not (src/'calendar_dates.txt').exists():raise ValueError('Missing service calendars')
    if path.exists():
        with path.open(newline='') as f:
            seen=set()
            for r in csv.DictReader(f):
                sid=int(r['service_id'])
                if sid not in result:continue
                if sid in seen:raise ValueError('Duplicate base calendar')
                seen.add(sid)
                a=max(0,utcday(gtdate(r['start_date']))-first);b=min(n,utcday(gtdate(r['end_date']))-first+1)
                if b<=a:continue
                if any(r[k] not in ('0','1') for k in WEEK):raise ValueError('Invalid weekday')
                result[sid]=sum(bs[i] for i,k in enumerate(WEEK) if r[k]=='1') & ((1<<b)-(1<<a))
    path=src/'calendar_dates.txt'
    if path.exists():
        with path.open(newline='') as f:
            for r in csv.DictReader(f):
                sid=int(r['service_id']);i=dates.get(r['date'])
                if sid not in result or i is None:continue
                if r['exception_type']=='1':result[sid]|=1<<i
                elif r['exception_type']=='2':result[sid]&=~(1<<i)
                else:raise ValueError('Invalid service exception')
    return result

class Words:
    def __init__(self):self.data=bytearray();self.index={};self.shortened=0
    def add(self,text):
        if text in self.index:return self.index[text]
        b=(' '.join(text.split()) or '?').encode('utf-8')
        if len(b)>95:b=b[:92].decode('utf-8','ignore').encode()+'…'.encode();self.shortened+=1
        tail=PAYLOAD-len(self.data)%PAYLOAD
        if tail<1+len(b):self.data.extend(bytes(tail))
        spot=len(self.data);self.index[text]=spot;self.data.append(len(b));self.data.extend(b)
        return spot

def site_key(s):
    # Nigiri creates N_station when a rail platform also serves as its own logical station.
    prefix=s.removesuffix('_station');v=int(prefix)*2+int(prefix!=s)
    if not 0<=v<=0xffffffff:raise ValueError('Station key exceeds format')
    return v

def append(dst,fmt,*args):dst.extend(fmt.pack(*args))

def build(src,dst,start,stop,writer='auto',sort_rows=100000,scratch=None):
    m=json.loads((src/'region.json').read_text())
    if m['schema']!=2:raise ValueError('Use a complete station-family extract')
    if writer not in ('auto','memory','disk'):raise ValueError('Choose auto, memory or disk for the writer')
    first,last=utcday(start),utcday(stop);maxsec=m['max_seconds']
    if first<0 or first>last or last>100000:raise ValueError('Invalid observation dates')
    mf=first-(maxsec+21600+86399)//86400;nd=last+2-mf # six-hour late and early limits include both sides of UTC midnight
    bits=masks(src,m['services'],mf,nd)
    with gzip.open(src/'places.json.gz','rt') as f:p=json.load(f)
    with gzip.open(src/'runs.jsonl.gz','rt',encoding='utf-8') as f:
        disk=writer=='disk' or (writer=='auto' and m['calls']>=500000)
        return write_tables(m,p,map(json.loads,f),bits,start,stop,mf,nd,dst,disk=disk,sort_rows=sort_rows,scratch=scratch)

def write_tables(m,p,records,bits,start,stop,mf,nd,dst,civil_header=None,*,disk=False,sort_rows=100000,scratch=None):
    """Both writers produce identical card pages. Large builds put the growing tables on disk."""
    with ExitStack() as stack:
        root=None
        if disk:
            parent=Path(scratch) if scratch else dst.parent
            parent.mkdir(parents=True,exist_ok=True)
            root=Path(stack.enter_context(tempfile.TemporaryDirectory(prefix='.ride-rows-',dir=parent)))
        def table(name):
            return DiskTable(stack.enter_context((root/name).open('w+b',buffering=128*1024))) if disk else bytearray()
        return _tables(m,p,records,bits,start,stop,mf,nd,dst,civil_header,table,Postings(root,sort_rows))

def _tables(m,p,records,bits,start,stop,mf,nd,dst,civil_header,table,sorter):
    first,last=utcday(start),utcday(stop);maxsec=m['max_seconds']
    mask_rows=nd+(84 if civil_header is not None else 0)
    outer=m['outer'];w,s,e,n=outer;gx=w//STEP*STEP;gy=s//STEP*STEP
    cols=(e-gx)//STEP+1;rows=(n-gy)//STEP+1
    if cols*rows>4000000:raise ValueError('Split large grid into regions (maximum 4,000,000 cells)')
    pool=sorted(set(bits.values())-{0})
    if len(pool)>65535:raise ValueError('Split region to fit its calendar dictionary')
    maskid={b:i for i,b in enumerate(pool)}
    names=p['names'];ids=sorted(names,key=site_key);index={s:i for i,s in enumerate(ids)}
    platforms={int(k):(index[s],lat,lon) for k,(s,lat,lon) in p['platforms'].items()}
    points=set((s,lat,lon) for s,lat,lon in platforms.values() if inside(outer,lat,lon))
    cover={q[0] for q in points};del p
    mixed=m.get('mixed_timepoints',False)
    if mixed and civil_header is None:raise ValueError('Mixed timepoints need the RNC2 civil-clock format')
    known=set();run=table('runs');calls=table('calls');words=Words();nr=nc=0
    def check_minimum():
        required=PAGE+U.size*(cols*rows+1)+RUN.size*nr+CALL.size*nc+POST.size*sum(sorter.counts.values())
        if required>CARD_LIMIT:raise ValueError('Split into regional card objects of at most 1 GiB')
    for vehicle,section,sid,stops in records:
        bit=bits[sid]
        if not bit:
            known.update(platforms[p][0] for p,_,_,flags,_ in stops if flags<16 and flags!=5)
            continue
        if not 2<=len(stops)<=65535 or nc+len(stops)>=2**32:raise ValueError('Invalid run size')
        im=maskid[bit]
        append(run,RUN,vehicle,sid,nc,section,len(stops),im,0)
        for i,(platform,arr,dep,flags,label) in enumerate(stops):
            site=platforms[platform][0]
            if not 0<=flags<=(31 if mixed else 15):raise ValueError('Unsupported call flags')
            # Apply the same working clock as Timetable::load before the
            # arrival index, hour buckets and maximum dwell are built.
            if 0<i<len(stops)-1 and arr==dep and (flags&15) in (0,1,4):
                arr-=min(60,(arr-stops[i-1][2])//2)
            append(calls,CALL,site,arr,dep,words.add(label),flags)
            if site in cover and flags<16 and flags!=5:sorter.add(site,arr,dep,nr,i,im)
        nc+=len(stops);nr+=1
        if nr%65536==0:check_minimum()
    check_minimum() # Stop before the external merge if even the mandatory rows exceed the file limit.
    cells=defaultdict(list)
    active_sites=len(sorter.counts);known.update(sorter.counts)
    for site,lat,lon in points:
        if site in known:cells[(lat-gy)//STEP*cols+(lon-gx)//STEP].append((lat,lon,site))
    grid=bytearray();places=bytearray()
    for i in range(rows*cols):
        append(grid,U,len(places)//PT.size)
        for t in sorted(cells.get(i,())):append(places,PT,*t)
    append(grid,U,len(places)//PT.size)
    sites=bytearray();posts=table('postings');hours=bytearray();nh=maxsec//3600+2
    if isinstance(run,DiskTable):run.f.flush();calls.f.flush()
    ordered=sorter.ordered()
    try:
        for i,k in enumerate(ids):
            count=sorter.counts[i];startbin=len(hours)//4 if count>128 else NO;md=0;h=0
            begin=len(posts)//POST.size
            for at in range(count):
                site,a,b,t,q,c=next(ordered)
                if site!=i:raise ValueError('Posting sort or count mismatch')
                if count>128:
                    while h<nh and h*3600<=a:append(hours,U,at);h+=1
                append(posts,POST,a,b,t,q,c);md=max(md,b-a)
            if count>128:
                while h<nh:append(hours,U,count);h+=1
            append(sites,SITE,site_key(k),words.add(names[k]),begin,count,startbin,md)
        if isinstance(posts,DiskTable):posts.f.flush()
        if next(ordered,None) is not None:raise ValueError('Extra sorted posting')
    finally:ordered.close()
    # A lookup fixes one service day and tests many runs. Its calendar bits are adjacent on the card.
    stride=(len(pool)+7)//8;masksraw=bytearray(mask_rows*stride)
    for i,mask in enumerate(pool):
        byte=i//8;bit=1<<(i%8)
        while mask:
            low=mask & -mask;masksraw[(low.bit_length()-1)*stride+byte]|=bit;mask-=low
    tables=[(U.size,grid),(PT.size,places),(SITE.size,sites),(4,hours),(POST.size,posts),
            (1,masksraw),(RUN.size,run),(CALL.size,calls),(1,words.data)]
    header=bytearray(PAGE)
    magic,version=(b'RNC2',2) if mixed else (b'RNC1',1) if civil_header is not None else (b'RNS2',2)
    HEAD.pack_into(header,0,magic,version,len(tables),bytes.fromhex(m['edition']),*m['box'],gx,gy,cols,rows,STEP,first,last,mf,nd,maxsec,nh,len(pool))
    if civil_header is not None:
        off=HEAD.size+len(tables)*DESC.size
        if off+len(civil_header)>PAGE-4:raise ValueError('Clock metadata exceeds the header')
        header[off:off+len(civil_header)]=civil_header
    page=1;layout=[];sizes={}
    for i,((width,data),name) in enumerate(zip(tables,('grid','points','sites','hours','postings','masks','runs','calls','names'))):
        ct=len(data)//width;cap=PAYLOAD//width
        if len(data)%width or ct>=2**32 or not cap:raise ValueError('Table size')
        DESC.pack_into(header,HEAD.size+i*DESC.size,page,ct,width,cap);count=(ct+cap-1)//cap
        layout.append((page,ct,width,cap));page+=count;sizes[name]=count*PAGE
    if page*PAGE>CARD_LIMIT:raise ValueError('Split into regional card objects of at most 1 GiB')
    seed=crc32(header[:-4]);U.pack_into(header,PAGE-4,seed)
    dst.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=dst.parent,delete=False) as f:tmp=Path(f.name)
    try:
        with tmp.open('wb') as out:
            out.write(header)
            for i,((_,data),(pg,ct,width,cap)) in enumerate(zip(tables,layout)):
                raw=isinstance(data,DiskTable)
                if raw:data.rewind()
                else:view=memoryview(data)
                for a in range(0,ct,cap):
                    used=min(cap,ct-a);b=bytearray(PAGE);PG.pack_into(b,0,b'RNP1',pg,i,used)
                    block=data.f.read(used*width) if raw else view[a*width:(a+used)*width]
                    if len(block)!=used*width:raise ValueError('Short scratch table')
                    b[12:12+used*width]=block
                    U.pack_into(b,PAGE-4,crc32(memoryview(b)[:-4],seed));out.write(b);pg+=1
        tmp.replace(dst)
    finally:tmp.unlink(missing_ok=True)
    return dict(bytes=page*PAGE,runs=nr,calls=nc,postings=len(posts)//POST.size,searchable_sites=len({t[2] for v in cells.values() for t in v}),
                sites_with_dated_calls=active_sites,platform_points=len(places)//PT.size,calendars=len(pool),truncated_names=words.shortened,table_bytes=sizes,
                writer='disk' if sorter.root is not None else 'memory',sort_spills=sorter.spills,sort_buffer_rows=sorter.limit,
                peak_raw_scratch_bytes=sorter.peak_bytes,
                first=start.isoformat(),last=stop.isoformat(),edition=m['edition'])

if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__);a.add_argument('region',type=Path);a.add_argument('output',type=Path)
    a.add_argument('--first',type=date.fromisoformat,required=True);a.add_argument('--last',type=date.fromisoformat,required=True)
    a.add_argument('--writer',choices=('auto','memory','disk'),default='auto')
    a.add_argument('--sort-rows',type=int,default=100000)
    a.add_argument('--scratch',type=Path,help='directory for temporary tables and sort runs')
    args=a.parse_args();t=time.monotonic()
    report=build(args.region,args.output,args.first,args.last,args.writer,args.sort_rows,args.scratch)
    from resource import getrusage,RUSAGE_SELF
    report.update(wall_seconds=round(time.monotonic()-t,2),peak_rss_kib=getrusage(RUSAGE_SELF).ru_maxrss)
    print(json.dumps(report,indent=2))
