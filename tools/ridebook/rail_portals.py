#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Index exact mapped surface, covered, and unknown edges along each dated field path."""
import argparse
from pathlib import Path
import struct
import zlib
from shadow_match import ROOT,field_lines,SURFACE,TUNNEL,UNKNOWN
def build(book,graph):
    lines=field_lines(book,graph);offsets=[0];rows=bytearray()
    for line in lines:
        for lo,hi,state in line.spans:rows.extend(struct.pack('<fB',hi,{SURFACE:1,TUNNEL:2,UNKNOWN:0}[state]))
        offsets.append(len(rows)//5)
    body=struct.pack('<IIH',zlib.crc32(book.read_bytes()),zlib.crc32(graph.read_bytes()),len(lines))+struct.pack('<'+'H'*len(offsets),*offsets)+rows
    return b'RF01'+struct.pack('<I',zlib.crc32(body))+body
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('output',type=Path);p.add_argument('--book',type=Path,default=ROOT/'travel.bin');p.add_argument('--map',type=Path,default=ROOT/'swiss.bin')
    a=p.parse_args();b=build(a.book,a.map);a.output.write_bytes(b);print(len(b),'bytes')
