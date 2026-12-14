# SPDX-License-Identifier: GPL-3.0-only
"""Order square raster blocks by H3 cell. Use a single resolution per directory."""
import struct

from h3.api import basic_int as h3
from mapterhorn_grid import LAT0, LON0, MX, MY


def compact(low, high, res):
    """Strip the common mode, resolution and trailing 7s from a split cell ID."""
    if not 0 <= res <= 8 or high >> 20 != 0x80 + res:
        raise ValueError('Check H3 cell mode and directory resolution')
    # Only the low 20 bits of high are part of the base cell and digits.
    extra = 3*res - 13
    head = high & 0xfffff
    if extra <= 0:
        return head >> -extra
    return (head << extra) | (low >> (32-extra))


def key(cell, res):
    return compact(cell & 0xffffffff, cell >> 32, res)


def expand(k, res):
    if not 0 <= res <= 8 or not 0 <= k < (1 << (7+3*res)):
        raise ValueError('Check compact cell number')
    pad = 45 - 3*res
    return ((0x80+res) << 52) | (k << pad) | ((1 << pad)-1)


def cell_at(x, y, res):
    return h3.latlng_to_cell(LAT0+y/MY, LON0+x/MX, res)


class Hexes:
    def __init__(self, res, step):
        self.res, self.step = res, step

    def owner(self, x, y):
        # x and y are raster indices. Positive world y points north.
        cell = cell_at((x+.5)*self.step, -(y+.5)*self.step, self.res)
        return key(cell, self.res)

    def neighbours(self, k):
        return {key(c, self.res) for c in h3.grid_disk(expand(k, self.res), 1)} - {k}


class Squares:
    def __init__(self, width):
        self.width = width

    def owner(self, x, y):
        return x//self.width, y//self.width

    def neighbours(self, k):
        x, y = k
        return {(x+i, y+j) for i in (-1, 0, 1) for j in (-1, 0, 1) if i or j}


class Directory:
    """A four-byte local address per raster block and a neighbour list per chunk."""
    def __init__(self, blocks, grouping):
        self.groups = {}
        for pos in sorted(blocks, key=lambda p: (p[1], p[0])):
            self.groups.setdefault(grouping.owner(*pos), []).append(pos)
        self.keys = sorted(self.groups)
        slot = {k: i for i, k in enumerate(self.keys)}
        self.links = [sorted(slot[j] for j in grouping.neighbours(k) if j in slot) for k in self.keys]
        self.address = {pos: (slot[k], i) for k, group in self.groups.items() for i, pos in enumerate(group)}
        if len(slot) >= 65535 or max(map(len, self.groups.values())) > 65535:
            raise ValueError('Split the region before assigning local addresses')

    def raster(self):
        return b''.join(struct.pack('<HH', *self.address[p]) for p in sorted(self.address, key=lambda p: (p[1], p[0])))

    def rings(self):
        # CSR: a 32-bit start offset per list and 16-bit local neighbours.
        data = bytearray()
        index = bytearray()
        for row in self.links:
            index.extend(struct.pack('<I', len(data)//2))
            data.extend(struct.pack(f'<{len(row)}H', *row))
        return index + struct.pack('<I', len(data)//2) + data
