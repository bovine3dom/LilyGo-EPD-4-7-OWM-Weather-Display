#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare the packed flash book to the original. Check the application and partition image off device."""
from pathlib import Path
import argparse
import hashlib
import struct
import zlib
import sys
HERE=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(HERE/'tools'/'field_atlas'))
from pack import HEADER, DIR

def parts(data):
    magic,version,n=HEADER.unpack_from(data);assert (magic,version)==(b'FATL',1) and n<=64
    pos=HEADER.size+n*DIR.size;out={}
    for i in range(n):
        k,off,size,crc=DIR.unpack_from(data,HEADER.size+i*DIR.size)
        assert k not in out and off==pos and size<=len(data)-pos
        out[k]=data[off:off+size];assert zlib.crc32(out[k])==crc;pos+=size
    assert pos==len(data);return out

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--env',choices=('h752_rail','h752_gnss','h752_codec','h752_battery','h752_europe','h752_search'),default='h752_rail');a=p.parse_args()
    directory=HERE/'firmware/atlas_pro';build=directory/'.pio/build'/a.env
    app=(build/'firmware.bin').read_bytes()
    assert len(app)<=0x640000
    if a.env in ('h752_europe','h752_search'):
        ui=(directory/'ui.bin').read_bytes()
        assert parts(ui).keys()=={b'PROJ',b'FONT',b'F024',b'F032',b'UX16',b'UX24',b'UX32',b'INFO'}
        assert len(zlib.decompress(parts(ui)[b'INFO']))==64800
        for blob in (ui,(directory/'zones_flash.bin').read_bytes(),(directory/'replay.bin').read_bytes()):
            assert app.count(blob)==1
        for tag in ('book_flash','book','travel','speeds','tracks','heights','portals','swiss','scenic','lakes','terrain','close','places','year'):
            data=directory/(tag+'.bin')
            if data.is_file():assert data.read_bytes() not in app,tag
        quick=(directory/'quick.bin').read_bytes()
        assert quick[:4]==b'QAT1' and quick in app
        assert b'BT2 screen ready' not in app
        if a.env=='h752_search':assert b'WIDEBENCH begin=' in app
        print(f'UI {len(ui):,} B. Edition-bound cache {len(quick):,} B.')
    else:
        check_field(directory,app,a.env=='h752_battery')
    check_partitions(build,app)

def check_field(directory,app,fixture=False):
    full=(directory/'book.bin').read_bytes()
    packed=(directory/'book_flash.bin').read_bytes();a,b=parts(full),parts(packed)
    for key in (b'IMGS',b'PRT2'):
        raw=a.pop(key,None);assert key not in b and (not raw or raw not in app)
    reference=directory/'book-reference.bin'
    if reference.is_file():
        old=parts(reference.read_bytes())
        pictures=list(struct.iter_unpack('<iiffffiII',old[b'PRT2']))
        for *_,off,size in pictures:
            assert size>0 and old[b'IMGS'][off:off+size] not in app
        print(f'{len(pictures)} host reference pictures ({len(old[b"IMGS"]):,} bytes) excluded from firmware.')
    a[b'ENDS']=(directory/'endpoints.bin').read_bytes();extra=0
    a[b'PLCS']=(directory/'places.bin').read_bytes();assert a[b'PLCS'] not in app
    a[b'RPLY']=(directory/'replay.bin').read_bytes();assert a[b'RPLY'] not in app
    a[b'YEAR']=(directory/'year.bin').read_bytes();assert a[b'YEAR'] not in app
    for old,new in ((b'VERT',b'ZVRT'),(b'EDGE',b'ZEDG'),(b'EIDS',b'DIDS'),(b'BINS',b'DBNS'),(b'F024',b'ZF24'),(b'F032',b'ZF32'),(b'RIDX',b'DRIX'),(b'PATH',b'DPTH'),(b'SCHD',b'ZTIM'),(b'ENDS',b'ZEND'),(b'PLCS',b'ZPLC'),(b'RPLY',b'ZRPL'),(b'YEAR',b'ZYER')):
        tag={b'VERT':b'DVRT',b'EDGE':b'DEDG'}.get(old)
        if tag in b:new=tag
        columns={b'VERT':b'CVRT',b'EDGE':b'CEDG'}.get(old)
        if columns in b:new=columns
        obj=b.pop(new);size,=struct.unpack_from('<I',obj);b[old]=zlib.decompress(obj[4:])
        if new==columns:
            width=8 if new==b'CVRT' else 9
            assert len(b[old])==size and size%width==0
            rows=bytearray(size);capacity=width*(1024//width)
            for i in range(0,size,capacity):
                block=b[old][i:i+capacity];n=len(block)//width
                for j in range(width):rows[i+j:i+len(block):width]=block[j*n:(j+1)*n]
            b[old]=bytes(rows);new=tag
        stride={b'DVRT':8,b'DEDG':9,b'DIDS':4,b'DBNS':12,b'DRIX':8,b'DPTH':12}.get(new,0)
        if stride:
            v=bytearray(b[old]);assert len(v)%stride==0
            for i in range(stride,len(v)):v[i]=(v[i]+v[i-stride])&255
            b[old]=bytes(v)
        assert len(b[old])==size;extra+=size
    assert a==b and len(app)<=0x640000 and full not in app
    terrain=(directory/'terrain.bin').read_bytes()
    if fixture:assert b'BT2 screen ready' in app and terrain not in app
    else:assert app.count(terrain)==1
    for blob in (packed,*[(directory/(name+'.bin')).read_bytes() for name in ('travel','speeds','tracks','heights','portals','swiss','zones_flash','scenic','lakes','close')]):
        assert app.count(blob)==1
    print(f'{len(a)} source sections verified. Net flash saving {len(full)+sum(len(a[k]) for k in (b"PLCS",b"ENDS",b"RPLY",b"YEAR"))-len(packed):,} B. Maximum extra PSRAM {extra:,} B.')

def check_partitions(build,app):
    partition=(build/'partitions.bin').read_bytes()
    entries=[struct.unpack_from('<HBBII16sI',partition,i) for i in range(0,len(partition)-31,32) if partition[i:i+2]==b'\xaa\x50']
    byname={name.rstrip(b'\0'):(offset,size) for _,_,_,offset,size,name,_ in entries}
    assert byname[b'nvs']==(0x9000,0x5000) and byname[b'app0']==(0x10000,0x640000) and byname[b'app1']==(0x650000,0x640000)
    assert byname[b'spiffs']==(0xc90000,0x360000)
    print(f'Image {len(app):,} B; {0x640000-len(app):,} B free; sha256 {hashlib.sha256(app).hexdigest()}')
    print(f'Partitions sha256 {hashlib.sha256(partition).hexdigest()}')

if __name__=='__main__':main()
