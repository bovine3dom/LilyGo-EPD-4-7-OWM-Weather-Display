#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Cross-check the split-word compressor, parent digits and local neighbour lists."""
from pathlib import Path
import struct
import sys
import unittest

from h3.api import basic_int as h3

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/field_atlas'))
from h3_chunks import Directory, Hexes, compact, expand, key


class Chunks(unittest.TestCase):
    def test_digits(self):
        for res in range(9):
            cells = set(h3.get_pentagons(res))
            for base in h3.get_res0_cells():
                cells.update(h3.grid_disk(h3.cell_to_center_child(base, res), 2))
            seen = set()
            for cell in cells:
                low, high = struct.unpack('<II', struct.pack('<Q', cell))
                k = compact(low, high, res)
                self.assertLess(k, 1 << 31)
                self.assertEqual(expand(k, res), cell)
                if res:
                    self.assertEqual(expand(k >> 3, res-1), h3.cell_to_parent(cell, res-1))
                self.assertNotIn(k, seen)
                seen.add(k)
            with self.assertRaises(ValueError):
                compact(low, high, (res+1) % 9)
        with self.assertRaises(ValueError):
            key(h3.latlng_to_cell(47.1, 9, 9), 9)

    def test_regions(self):
        for res, step in ((5, 2560), (6, 768), (7, 768)):
            grid = Hexes(res, step)
            positions = [(i, j) for j in range(-28, 29) for i in range(-45, 28)]
            d = Directory(positions, grid)
            raster = d.raster()
            for pos, (slot, offset) in zip(positions, struct.iter_unpack('<HH', raster), strict=True):
                self.assertEqual(d.groups[d.keys[slot]][offset], pos)
            blob = d.rings()
            n = len(d.keys)+1
            offsets = struct.unpack_from(f'<{n}I', blob)
            self.assertEqual(4*n+2*offsets[-1], len(blob))
            for i, k in enumerate(d.keys):
                a, b = offsets[i:i+2]
                linked = struct.unpack_from(f'<{b-a}H', blob, 4*n+2*a)
                self.assertEqual({d.keys[j] for j in linked}, grid.neighbours(k) & d.groups.keys())
                for j in linked:
                    self.assertIn(i, d.links[j])
            for c in h3.get_pentagons(res):
                self.assertEqual(len(grid.neighbours(key(c, res))), 5)


if __name__ == '__main__':
    unittest.main()
