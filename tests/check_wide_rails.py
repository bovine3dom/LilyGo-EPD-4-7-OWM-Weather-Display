#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check the small-scale railway layer without an atlas download."""
import hashlib
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/field_atlas'))
import wide_rails as rails


def segments(data):
    pos = 0
    while pos < len(data):
        n, x, y = struct.unpack_from('<Bhh', data, pos)
        pos += 5
        for dx, dy in struct.iter_unpack('<bb', data[pos:pos+2*n]):
            yield tuple(sorted(((x, y), (x+dx, y+dy))))
            x, y = x+dx, y+dy
        pos += 2*n


class Overview(unittest.TestCase):
    def test_dense_network(self):
        # Each row fills the same coarse map cells as its neighbours.
        # The old grid renderer put diagonal strokes between these lines.
        nodes, ways = [], []
        for i in range(24):
            for lon in (8, 9, 10, 11, 12):
                nodes.append(f'<node id="{len(nodes)+1}" lat="{50+i*.02}" lon="{lon}"/>')
            refs = ''.join(f'<nd ref="{5*i+j}"/>' for j in range(1, 6))
            usage = 'main' if i % 2 else 'branch'
            ways.append(f'<way id="{i+1}">{refs}<tag k="railway" v="rail"/><tag k="usage" v="{usage}"/></way>')
        with tempfile.TemporaryDirectory() as d:
            src = Path(d)/'rows.osm'
            src.write_text('<osm version="0.6">' + ''.join(nodes+ways) + '</osm>')
            track = bytearray(164)
            track[:4] = b'RLT1'
            struct.pack_into('<4i', track, 40, 700000, 4900000, 1300000, 5100000)
            track[132:] = hashlib.sha256(src.read_bytes()).digest()
            data = rails.build(track, src)
            track[132] ^= 1
            with self.assertRaises(ValueError):
                rails.build(track, src)
        rails.check(data)
        split = 4+struct.unpack_from('<I', data)[0]
        for layer, rows in ((data[4:split], 24), (data[split:], 12)):
            edges = list(segments(layer))
            self.assertEqual(len({y for (_, y), _ in edges}), rows)
            self.assertTrue(all(y == v and 0 < u-x <= 127 for (x, y), (u, v) in edges))
        with self.assertRaises(ValueError):
            rails.check(data[:-1])

    def test_branch_loop_and_record_limit(self):
        path = [(x, x % 2) for x in range(300)]
        edges = set(zip(path, path[1:]))
        edges.update([((0, 0), (0, 4)), ((0, 4), (0, 8)), ((0, 8), (4, 8)), ((0, 4), (4, 8))])
        packed = rails.encode(edges, 0)
        self.assertCountEqual(segments(packed), edges)
        self.assertEqual(rails.encode(reversed(sorted(edges)), 0), packed)


if __name__ == '__main__':
    unittest.main()
