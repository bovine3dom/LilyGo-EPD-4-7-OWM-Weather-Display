#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare independently decodable map blocks. Check every Zstandard round trip."""
import argparse
import ctypes as C
import ctypes.util
import json
from pathlib import Path
import struct
import zlib


def compare(directory, level):
    z = C.CDLL(ctypes.util.find_library('zstd') or 'libzstd.so.1')
    for name, args in [('ZSTD_compressBound',[C.c_size_t]),('ZSTD_compress',[C.c_void_p,C.c_size_t,C.c_void_p,C.c_size_t,C.c_int]),
                       ('ZSTD_decompress',[C.c_void_p,C.c_size_t,C.c_void_p,C.c_size_t])]:
        fn=getattr(z,name); fn.argtypes=args; fn.restype=C.c_size_t
    groups={}
    def add(key, data):
        raw=zlib.decompress(data); buf=C.create_string_buffer(z.ZSTD_compressBound(len(raw)))
        n=z.ZSTD_compress(buf,len(buf),raw,len(raw),level); out=C.create_string_buffer(len(raw))
        if n>len(buf) or z.ZSTD_decompress(out,len(out),buf,n)!=len(raw) or out.raw!=raw:raise ValueError(key)
        row=groups.setdefault(key,dict(blocks=0,deflate=0,zstd=0));row['blocks']+=1;row['deflate']+=len(data);row['zstd']+=n
    visit(directory,add)
    return dict(level=level,groups=groups,gross_saved=sum(r['deflate']-r['zstd'] for r in groups.values()))


def visit(directory,add):
    """Visit the same independently addressed map streams on each comparison."""
    book=(directory/'book_flash.bin').read_bytes();magic,v,n=struct.unpack_from('<4sHH',book);assert (magic,v)==(b'FATL',1)
    sections={}
    for tag,off,size,crc in struct.iter_unpack('<4sIII',book[8:8+16*n]):
        s=book[off:off+size];assert len(s)==size and zlib.crc32(s)==crc;sections[tag]=s
    for *_,off,size in struct.iter_unpack('<iiffffiII',sections.get(b'PRT2',b'')):add('Pilot pages',sections[b'IMGS'][off:off+size])
    for tags in ((b'CVRT',b'DVRT',b'ZVRT'),(b'DEDG',b'ZEDG'),(b'DIDS',b'ZIDS')):
        add('Pilot graph',next(sections[k] for k in tags if k in sections)[4:])
    for k in (b'FREF',b'INFO'):add('Pilot cards',sections[k])
    b=(directory/'swiss.bin').read_bytes();header=struct.unpack_from('<4s7I',b);assert header[0]==b'CHM1';off=32
    for k,n in zip(('Field graph','Field names','Field shade'),header[-3:]):
        if k=='Field shade' and b[off:off+4]==b'SHD1':
            w,h,_,side=struct.unpack_from('<IIHH',b,off+12)
            count=((w+side-1)//side)*((h+side-1)//side)
            starts=struct.unpack_from(f'<{count+1}I',b,off+24)
            first=off+24+4*len(starts)
            assert first+starts[-1]==off+n
            for lo,hi in zip(starts,starts[1:]):
                if hi>lo:add(k,b[first+lo:first+hi])
        elif n:add(k,b[off+4:off+n])
        off+=n
    assert off==len(b)
    add('Clock zones',(directory/'zones.bin').read_bytes()[8:])
    if (directory/'scenic.bin').exists():add('Scenery lines',(directory/'scenic.bin').read_bytes()[4:])
    if (directory/'close.bin').is_file():
        b=(directory/'close.bin').read_bytes();assert b[:4]==b'HAT1';n=struct.unpack_from('<I',b,4)[0]
        for x,y,off,size,crc in struct.iter_unpack('<hhIII',b[16:16+16*n]):
            chunk=b[off:off+size];assert zlib.crc32(chunk)==crc;add('Close shade',chunk)
    for name,p in [('Core elevations',directory/'terrain.bin'),('Fine elevations',directory.parents[1]/'examples/field-atlas/switzerland/terrain-detail.bin')]:
        if p.is_file():
            b=p.read_bytes();assert b[:4]==b'ELV1';n=struct.unpack_from('<I',b,8)[0]
            for *_,off,size,crc in struct.iter_unpack('<hhBBHIII',b[32:32+20*n]):
                chunk=b[off:off+size];assert zlib.crc32(chunk)==crc;add(name,chunk)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('directory',type=Path);p.add_argument('--level',type=int,default=19)
    a=p.parse_args();print(json.dumps(compare(a.directory,a.level),indent=2))
