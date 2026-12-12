# SPDX-License-Identifier: GPL-3.0-only
"""Losslessly compress the pilot's lookup tables for the radio build."""
from pathlib import Path
from tempfile import NamedTemporaryFile
import struct
import sys
import zlib

def compress(directory):
    sys.path.insert(0,str(directory.parents[1]/'tools/field_atlas'))
    from pack import HEADER,DIR,write
    def sections(p):
        blob=p.read_bytes();magic,version,n=HEADER.unpack_from(blob)
        if (magic,version)!=(b'FATL',1) or n>64:raise ValueError('book directory')
        end=HEADER.size+n*DIR.size;parts={}
        for i in range(n):
            key,off,size,crc=DIR.unpack_from(blob,HEADER.size+i*DIR.size);data=blob[off:off+size]
            if off!=end or len(data)!=size or zlib.crc32(data)!=crc:raise ValueError('book section')
            parts[key.decode()]=data;end+=size
        if end!=len(blob) or len(parts)!=n:raise ValueError('book size')
        return parts
    src=directory/'book.bin';dst=directory/'book_flash.bin'
    parts=sections(src)
    for tag in ('IMGS','PRT2'):parts.pop(tag,None)  # Host-only visual references.
    parts['ENDS']=(directory/'endpoints.bin').read_bytes()
    parts['PLCS']=(directory/'places.bin').read_bytes()
    parts['RPLY']=(directory/'replay.bin').read_bytes()
    parts['YEAR']=(directory/'year.bin').read_bytes()
    for original,packed in [('VERT','ZVRT'),('EDGE','ZEDG'),('EIDS','DIDS'),('BINS','DBNS'),('F024','ZF24'),('F032','ZF32'),('RIDX','DRIX'),('PATH','DPTH'),('SCHD','ZTIM'),('ENDS','ZEND'),('PLCS','ZPLC'),('RPLY','ZRPL'),('YEAR','ZYER')]:
        raw=parts.pop(original)
        stride={'ZVRT':8,'ZEDG':9,'DIDS':4,'DBNS':12,'DRIX':8,'DPTH':12}.get(packed,0)
        if stride:
            # Keep each byte's difference from the same column in the preceding record.
            delta=raw[:stride]+bytes((v-prev)&255 for v,prev in zip(raw[stride:],raw))
            b=zlib.compress(delta,9);plain=zlib.compress(raw,9) if packed in ('ZVRT','ZEDG') else None
            if plain is not None:
                if len(b)<len(plain):packed='D'+packed[1:]
                else:b=plain
            if original=='VERT':
                # Adjacent vertex deltas have similar high bytes. Group each byte column
                # in 128-record blocks so the decoder needs only 1 KiB of scratch space.
                if len(delta)%stride:raise ValueError('vertex size')
                cols=b''.join(delta[i+j:i+1024:stride] for i in range(0,len(delta),1024) for j in range(stride))
                columns=zlib.compress(cols,9)
                if len(columns)<len(b):b=columns;packed='CVRT'
        else:b=zlib.compress(raw,9)
        parts[packed]=struct.pack('<I',len(raw))+b
    # Preserve the timestamp on incremental builds.
    if dst.exists() and sections(dst)==parts:return
    with NamedTemporaryFile(dir=directory,delete=False) as f:tmp=Path(f.name)
    try:write(tmp,parts);tmp.replace(dst)
    finally:tmp.unlink(missing_ok=True)

if __name__=='__main__':
    compress(Path(__file__).resolve().parent)
