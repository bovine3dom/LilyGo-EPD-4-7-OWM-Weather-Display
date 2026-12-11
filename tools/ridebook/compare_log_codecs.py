#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Estimate lossless storage for bounded, independently recoverable ride-log blocks. Print sizes only."""
import argparse
import ctypes as C
import ctypes.util
import json
from pathlib import Path
import zlib
from decode_flight import ROW, slots


def bind(lib, name, result, *args):
    f=getattr(lib,name);f.restype=result;f.argtypes=args
    return f


def compare(data, groups=(1,8,32)):
    # Compare only the written, checksummed records of an exact USB export.
    if not data or len(data)%ROW.size or sum(r is not None for r in slots(data))*ROW.size!=len(data):
        raise ValueError('Supply an exact export of complete, valid ride records')
    ptr,n,i=C.c_void_p,C.c_size_t,C.c_int
    z=C.CDLL(ctypes.util.find_library('zstd') or 'libzstd.so.1')
    l=C.CDLL(ctypes.util.find_library('lz4') or 'liblz4.so.1')
    zb=bind(z,'ZSTD_compressBound',n,n);zc=bind(z,'ZSTD_compress',n,ptr,n,ptr,n,i);zd=bind(z,'ZSTD_decompress',n,ptr,n,ptr,n)
    lb=bind(l,'LZ4_compressBound',i,i);lc=bind(l,'LZ4_compress_default',i,ptr,ptr,i,i);ld=bind(l,'LZ4_decompress_safe',i,ptr,ptr,i,i)
    report={}
    for count in groups:
        if not 1<=count<=512:raise ValueError('block row count')
        step=ROW.size*count
        sizes=dict.fromkeys(('zlib1','lz4fast','zstd1','zstd3'),0)
        blocks=0
        for at in range(0,len(data),step):
            raw=data[at:at+step];m=len(raw);bound=max(zb(m),lb(m));buf=C.create_string_buffer(bound);out=C.create_string_buffer(m)
            b=zlib.compress(raw,1)
            if zlib.decompress(b)!=raw:raise ValueError('zlib round trip')
            values=[len(b)]
            used=lc(raw,buf,m,bound)
            if not 0<used<=bound or ld(buf,out,used,m)!=m or out.raw!=raw:raise ValueError('LZ4 round trip')
            values.append(used)
            for level in (1,3):
                used=zc(buf,bound,raw,m,level)
                if used>bound or zd(out,m,buf,used)!=m or out.raw!=raw:raise ValueError('zstd round trip')
                values.append(used)
            # Model a 12-byte block header (format, lengths, checksum), a plain-block escape and 4-byte alignment.
            for key,used in zip(sizes,values):sizes[key]+=12+((min(used,m)+3)&~3)
            blocks+=1
        report[str(count)]={'blocks':blocks,**sizes}
    return {'records':len(data)//ROW.size,'current_bytes':len(data),'header_bytes':12,'alignment_bytes':4,'rows_per_block':report}


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('ride',type=Path);a=p.parse_args()
    print(json.dumps(compare(a.ride.read_bytes()),indent=2))
