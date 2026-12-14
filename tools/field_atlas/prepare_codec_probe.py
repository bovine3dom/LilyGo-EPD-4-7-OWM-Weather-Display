#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Prepare the optional field build from pinned, locally supplied upstream source archives and atlas fixtures."""
import argparse
from hashlib import sha256
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zlib

ZSTD='37d7284556b20954e56e1ca85b80226768902e2edabd3b649e9e72c0c9012ee3'
LZ4='537512904744b35e232912055ccf8ec66d768639ff3abe5788d90d792ec5f48b'

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--lz4-only',action='store_true',help='Prepare the SD acceleration build')
    p.add_argument('project',type=Path)
    p.add_argument('fixtures',type=Path,nargs='?')
    p.add_argument('zstd_archive',type=Path,nargs='?')
    p.add_argument('lz4_archive',type=Path)
    a=p.parse_args()
    if a.lz4_only and (a.fixtures or a.zstd_archive):
        p.error('Use --lz4-only PROJECT LZ4_ARCHIVE')
    if not a.lz4_only and not (a.fixtures and a.zstd_archive):
        p.error('Supply PROJECT FIXTURES ZSTD_ARCHIVE LZ4_ARCHIVE')
    dest=a.project.resolve()/'.pio'/'codec-lab';src=dest/'src';inc=dest/'include';src.mkdir(parents=True,exist_ok=True);inc.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        d=Path(tmp)
        archives=[(a.lz4_archive,LZ4)]
        if not a.lz4_only:archives.append((a.zstd_archive,ZSTD))
        for file,expected in archives:
            if sha256(file.read_bytes()).hexdigest()!=expected:raise ValueError('Unexpected upstream source archive: '+file.name)
            with tarfile.open(file) as t:t.extractall(d,filter='data')
        z=d/'zstd-1.5.7';single=z/'build/single_file_libs';l=d/'lz4-1.10.0'
        for file,target in [(l/'lib/lz4.c',src/'lz4.c'),(l/'lib/lz4.h',inc/'lz4.h'),(l/'lib/LICENSE',dest/'LZ4-LICENSE')]:
            shutil.copyfile(file,target)
        if a.lz4_only:
            print(dest)
            return
        subprocess.run([sys.executable,'combine.py','-r','../../lib','-x','legacy/zstd_legacy.h','-o',src/'zstddecode.c','zstddeclib-in.c'],cwd=single,check=True)
        # Keep the one-shot decoder small. These options select decoding paths; the wire format stays unchanged.
        zsrc=src/'zstddecode.c';zsrc.write_bytes(b'#define HUF_FORCE_DECOMPRESS_X1\n#define ZSTD_FORCE_DECOMPRESS_SEQUENCES_SHORT\n'+zsrc.read_bytes())
        for file,target in [(z/'lib/zstd.h',inc/'zstd.h'),(z/'lib/zstd_errors.h',inc/'zstd_errors.h'),(z/'LICENSE',dest/'ZSTD-LICENSE')]:
            shutil.copyfile(file,target)
    data=(a.fixtures/'codec-samples.bin').read_bytes();assert 0<len(data)<100000
    (src/'atlas_blob.c').write_text('const unsigned char atlasCodecBytes[]={\n'+''.join(','.join(map(str,data[i:i+32]))+',\n' for i in range(0,len(data),32))+'};\n')
    header=(a.fixtures/'codec_samples.h').read_text();(inc/'codec_samples.h').write_text(header+'static constexpr unsigned CodecCookie=0x%08xu;\n'%zlib.crc32(data+b'field-codec-v1'))
    print(dest)
if __name__=='__main__':main()
