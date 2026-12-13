#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import struct
import sys
import unittest
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from rail_signals import direction, approaches, simplified, field_bytes
from route_speeds import directed, match


class Way:
    def __init__(self, *ids):
        self.tags = {'railway': 'rail', 'maxspeed:forward': '120', 'maxspeed:backward': '60'}
        self.nodes = [type('Node', (), {'ref': i}) for i in ids]


class Signals(unittest.TestCase):
    def test_kinds(self):
        tags = {'railway': 'signal', 'railway:signal:direction': 'forward'}
        self.assertEqual(direction(tags), 0)
        tags['railway:signal:distant'] = 'yes'
        self.assertEqual(direction(tags), 0)
        tags['railway:signal:combined'] = 'CH-FDV:n'
        self.assertEqual(direction(tags), 1)
        tags['railway:signal:direction'] = 'both'
        self.assertEqual(direction(tags), 3)
        del tags['railway:signal:direction']
        self.assertEqual(direction(tags), 0)

    def test_canonical_node_order_and_clipping(self):
        ways = [Way(90, 80, 5, 6, 22)]
        spool = [(5, 80, 0), (5, 6, 0), (6, 22, 0)]
        self.assertEqual(list(match(iter(spool), ways)), [(60, 120, 0), (120, 60, 0), (120, 60, 0)])
        def collect(signals):
            return approaches(signals, directed(iter(spool), ways, lambda tags: None))
        self.assertEqual(collect({5: 1}), [1])
        self.assertEqual(collect({5: 2}), [3])
        self.assertEqual(collect({5: 3, 6: 1}), [1, 2, 3])
        self.assertEqual(collect({80: 1}), [])
        self.assertEqual(approaches({5: 1}, [(70, 5, None), (6, 5, None)]), [])

    def test_reduced_way(self):
        points = {1: (0, 0), 2: (30, 2), 3: (100, 0), 4: (100, 90)}
        seen = []
        simplified([1, 2, 3, 4], [1, 3, 4], points, {2: 1, 3: 2},
                   lambda *row: seen.append(row))
        self.assertEqual(seen, [(2, (0, 0), (100, 0), .3, 1),
                                (3, (100, 0), (100, 90), 0, 2)])

    def test_sheet(self):
        data = field_bytes([[], [(121, 2), (119, 2), (120, 1)]], 777, 999)
        self.assertEqual(struct.unpack('<4sIIIH5H', data),
                         (b'FSG1', zlib.crc32(data[8:]), 777, 999, 2, 0, 0, 2, 24, 25))
        with self.assertRaises(ValueError):
            field_bytes([[(400000, 1)]], 0, 0)


if __name__ == '__main__':
    unittest.main()
