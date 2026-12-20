# SPDX-License-Identifier: GPL-3.0-only
"""Keep the world clock tree in mapped flash. Expand one small page per tree level."""
from pathlib import Path
import struct
import zlib

PAGE=8192


def pages(raw):
    n=(len(raw)+PAGE-1)//PAGE
    blob=bytearray(4+5*n);struct.pack_into('<I',blob,0,len(raw))
    for i in range(n):
        block=raw[i*PAGE:(i+1)*PAGE]
        def encode(mode):
            # Each node contains four little-endian child IDs. Keep like bytes together
            # while retaining independent random access to every 8 KiB page.
            v=columns if mode&0x80 else block
            stride=mode&0x7f
            if stride:v=v[:stride]+bytes((x-y)&255 for x,y in zip(v[stride:],v))
            # A filtered stream saves flash on some sparse pages. Both
            # streams use the same decoder and page layout on the badge.
            filtered=zlib.compressobj(9,strategy=zlib.Z_FILTERED)
            return min(zlib.compress(v,9),filtered.compress(v)+filtered.flush(),key=len),mode
        columns=b''.join(block[j::8] for j in range(8))
        modes=(0,2,8,0x80,0x81) if len(block)%8==0 else (0,2,8)
        data,mode=min(map(encode,modes),key=lambda p:len(p[0]))
        struct.pack_into('<IB',blob,4+i*5,len(blob),mode);blob.extend(data)
    return bytes(blob)


def build(directory):
    src=directory/'zones.bin';dst=directory/'zones_flash.bin'
    if dst.exists() and dst.stat().st_mtime_ns>max(src.stat().st_mtime_ns,Path(__file__).stat().st_mtime_ns):return
    z=src.read_bytes();data=zlib.decompress(z[8:]);magic,version,n=struct.unpack_from('<4sHH',data)
    if z[:4]!=b'ZLB1' or len(data)!=int.from_bytes(z[4:8],'little') or (magic,version)!=(b'FATL',1) or n>64:
        raise ValueError('World zone directory')
    result=bytearray(struct.pack('<4sHH',b'ZPG4',1,n))+bytearray(16*n)
    for i in range(n):
        key,start,size,crc=struct.unpack_from('<4sIII',data,8+16*i);raw=data[start:start+size]
        if len(raw)!=size or zlib.crc32(raw)!=crc:raise ValueError('World zone section')
        if key==b'TIME':
            if not raw or len(raw)>40960:raise ValueError('World zone transition size')
            encoded=struct.pack('<I',len(raw))+zlib.compress(raw,9)
        elif key==b'ROOT' or key.startswith(b'NOD'):encoded=pages(raw)
        else:encoded=raw
        struct.pack_into('<4sIII',result,8+16*i,key,len(result),len(encoded),zlib.crc32(encoded));result.extend(encoded)
    tmp=dst.with_suffix('.tmp');tmp.write_bytes(result);tmp.replace(dst)


if __name__=='__main__':build(Path(__file__).resolve().parent)
