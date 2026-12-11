#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare lossless encoders on the actual independent atlas blocks. Time the target separately."""
import argparse
from collections import defaultdict
import ctypes as C
import ctypes.util
import hashlib
import json
from pathlib import Path
import struct
import zlib
from compare_map_codecs import visit

NAMES=('installed_deflate','libdeflate12','zstd3','zstd19','lz4hc12')


def fn(lib,name,ret,args):
    f=getattr(lib,name);f.restype=ret;f.argtypes=args;return f


class Encoders:
    def __init__(self):
        ptr,size,i=C.c_void_p,C.c_size_t,C.c_int
        self.libs=[C.CDLL(ctypes.util.find_library(n) or f'lib{n}.so') for n in ('deflate','zstd','lz4')];d,z,l=self.libs
        self.context=fn(d,'libdeflate_alloc_compressor',ptr,[i])(12)
        if not self.context:raise MemoryError('libdeflate')
        self.free=fn(d,'libdeflate_free_compressor',None,[ptr]);self.db=fn(d,'libdeflate_zlib_compress_bound',size,[ptr,size]);self.dc=fn(d,'libdeflate_zlib_compress',size,[ptr,ptr,size,ptr,size]);self.zb=fn(z,'ZSTD_compressBound',size,[size]);self.zc=fn(z,'ZSTD_compress',size,[ptr,size,ptr,size,i]);self.zd=fn(z,'ZSTD_decompress',size,[ptr,size,ptr,size]);self.lb=fn(l,'LZ4_compressBound',i,[i]);self.lc=fn(l,'LZ4_compress_HC',i,[ptr,ptr,i,i,i]);self.ld=fn(l,'LZ4_decompress_safe',i,[ptr,ptr,i,i]);self.versions=dict(zstd=fn(z,'ZSTD_versionString',C.c_char_p,[])().decode(),lz4=fn(l,'LZ4_versionString',C.c_char_p,[])().decode(),zlib=zlib.ZLIB_RUNTIME_VERSION)
    def close(self):self.free(self.context);self.context=None
    def encode(self,stream):
        raw=zlib.decompress(stream);n=len(raw);bound=max(self.db(self.context,n),self.zb(n),self.lb(n));buf=C.create_string_buffer(bound);out=C.create_string_buffer(n)
        k=self.dc(self.context,raw,n,buf,bound);d=buf.raw[:k]
        if not k or zlib.decompress(d)!=raw:raise ValueError('libdeflate round trip')
        values=[stream,d]
        for level in (3,19):
            k=self.zc(buf,bound,raw,n,level)
            if k>bound or self.zd(out,n,buf,k)!=n or out.raw!=raw:raise ValueError('zstd round trip')
            values.append(buf.raw[:k])
        k=self.lc(raw,buf,n,bound,12)
        if k<=0 or self.ld(buf,out,k,n)!=n or out.raw!=raw:raise ValueError('lz4 round trip')
        values.append(buf.raw[:k]);return raw,values


def run(directory,fixtures=None):
    groups={};blocks=defaultdict(list);e=Encoders();finger=hashlib.sha256()
    def add(key,stream):
        raw,encoded=e.encode(stream);g=groups.setdefault(key,dict(blocks=0,raw=0,**dict.fromkeys(NAMES,0)))
        g['blocks']+=1;g['raw']+=len(raw);finger.update(struct.pack('<I',len(stream)));finger.update(stream)
        for name,value in zip(NAMES,encoded):g[name]+=len(value)
        if fixtures and key in ('Close shade','Core elevations'):blocks[key].append((len(stream),g['blocks']-1))
    try:
        visit(directory,add)
        # The EIDS source index is unchanged. Show the effect of the input representation independently of the codec.
        book=(directory/'book.bin').read_bytes();n=struct.unpack_from('<H',book,6)[0]
        off,size,crc=next((o,s,c) for k,o,s,c in struct.iter_unpack('<4sIII',book[8:8+16*n]) if k==b'EIDS');orig=book[off:off+size];assert zlib.crc32(orig)==crc
        filtered=orig[:4]+bytes((x-y)&255 for x,y in zip(orig[4:],orig));focus={}
        for name,data in [('indices',orig),('delta_indices',filtered)]:focus[name]=dict(zip(NAMES,map(len,e.encode(zlib.compress(data,9))[1])))
        if fixtures:
            fixtures.mkdir(parents=True,exist_ok=True);samples=[];payload=bytearray()
            for key,rows in blocks.items():
                file,head,side=('terrain.bin',32,20) if key=='Core elevations' else ('close.bin',16,16);b=(directory/file).read_bytes()
                index=sorted(rows)[len(rows)//2][1];o,n,c=struct.unpack_from('<III',b,head+index*side+side-12);stream=b[o:o+n];assert zlib.crc32(stream)==c
                raw,values=e.encode(stream);spans=[]
                for v in values:
                    spans.append((len(payload),len(v)));payload.extend(v)
                samples.append(dict(group=key,index=index,raw=len(raw),crc=zlib.crc32(raw),spans=spans))
            (fixtures/'codec-samples.bin').write_bytes(payload)
            (fixtures/'codec_samples.h').write_text('// Generated from independent, median-size field blocks.\n'+
                'static const CodecSample codecSamples[]={\n'+''.join('{"%s",%d,%d,0x%08xu,{%s}},\n'%(s['group'],s['index'],s['raw'],s['crc'],','.join('{%d,%d}'%tuple(x) for x in s['spans'])) for s in samples)+'};\n')
            (fixtures/'samples.json').write_text(json.dumps(samples,indent=2)+'\n')
        totals={k:sum(g[k] for g in groups.values()) for k in ('blocks','raw',*NAMES)}
        return dict(source_sha256=finger.hexdigest(),versions=e.versions,groups=groups,total=totals,edge_index_bytes=focus)
    finally:e.close()

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('directory',type=Path);p.add_argument('--fixtures',type=Path);a=p.parse_args();print(json.dumps(run(a.directory,a.fixtures),indent=2))
