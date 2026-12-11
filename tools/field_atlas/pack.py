# SPDX-License-Identifier: GPL-3.0-only
"""Little-endian seekable atlas v1. The host reader verifies each section."""
import itertools
import json
import struct
import zlib
from pathlib import Path

HEADER = struct.Struct('<4sHH')
DIR = struct.Struct('<4sIII')
BINS = struct.Struct('<hhII')
TIDX = struct.Struct('<hhIHB')
LABEL = struct.Struct('<iiBII')
BIN = 512


def records(fmt, rows):
    s = struct.Struct(fmt)
    return b''.join(s.pack(*row) for row in rows)


def encode_tile(data):
    out = bytearray()
    for value, run in itertools.groupby(data):
        n = sum(1 for _ in run)
        while n:
            count = min(n, 255)
            out.extend((count, value))
            n -= count
    return (1, out) if len(out) < len(data) else (0, data)


def decode_tile(codec, data):
    if codec == 1 and len(data) % 2 == 0:
        data = b''.join(bytes([v])*n for n, v in zip(data[::2], data[1::2]))
    elif codec != 0:
        raise ValueError('bad terrain codec')
    if len(data) != 1024:
        raise ValueError('bad terrain block length')
    return data


def write(path, sections):
    offset = HEADER.size + DIR.size*len(sections)
    directory = bytearray(HEADER.pack(b'FATL', 1, len(sections)))
    for tag, data in sections.items():
        directory.extend(DIR.pack(tag.encode(), offset, len(data), zlib.crc32(data)))
        offset += len(data)
    tmp = path.with_suffix('.tmp')
    tmp.write_bytes(directory + b''.join(sections.values()))
    tmp.replace(path)


class Atlas:
    def __init__(self, path):
        buf = Path(path).read_bytes()
        magic, version, count = HEADER.unpack_from(buf)
        if (magic, version) != (b'FATL', 1) or count > 64:
            raise ValueError('unknown atlas')
        self.parts = {}
        end = HEADER.size + DIR.size*count
        for i in range(count):
            tag, offset, length, crc = DIR.unpack_from(buf, HEADER.size + i*DIR.size)
            name = tag.decode('ascii')
            data = buf[offset:offset+length]
            if offset != end or len(data) != length or zlib.crc32(data) != crc or name in self.parts:
                raise ValueError('bad atlas section: '+name)
            self.parts[name] = data
            end += length
        if end != len(buf):
            raise ValueError('trailing data')
        self.meta = json.loads(self.parts['META'])
        self.nodes = list(struct.iter_unpack('<ii', self.parts['VERT']))
        self.edges = list(struct.iter_unpack('<IIB', self.parts['EDGE']))
        self.ride = [v for v, in struct.iter_unpack('<I', self.parts['RIDE'])]
        self.bins = {(x,y):(first,n) for x,y,first,n in BINS.iter_unpack(self.parts['BINS'])}
        self.refs = [e for e, in struct.iter_unpack('<I', self.parts['EIDS'])]
        self.tiles = {(x,y):(p,n,c) for x,y,p,n,c in TIDX.iter_unpack(self.parts['TIDX'])}
        table = self.parts['TEXT']
        self.labels = [(x,y,k,r,table[o:table.index(b'\0',o)].decode())
                       for x,y,k,r,o in LABEL.iter_unpack(self.parts['LABL'])]

    def terrain(self, key):
        p,n,c = self.tiles[key]
        return decode_tile(c, self.parts['TERR'][p:p+n])

    def visible_edges(self, x0, y0, x1, y1):
        out = set()
        for i in range(int(x0//BIN), int(x1//BIN)+1):
            for j in range(int(y0//BIN), int(y1//BIN)+1):
                p,n = self.bins.get((i,j), (0,0))
                out.update(self.refs[p:p+n])
        return sorted(out)
