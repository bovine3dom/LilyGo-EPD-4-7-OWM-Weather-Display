#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Test the optional platform links in the host router."""
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT/'tools/ridebook'), str(ROOT/'tools/field_atlas')]
from station_links import connections, EDGE, SPEED, SIDING


def node(ref, x):
    location = SimpleNamespace(valid=lambda: True, x=x*100, y=450000000)
    return SimpleNamespace(ref=ref, location=location)


def way(**tags):
    attrs = {'railway': 'narrow_gauge', 'service': 'siding', 'maxspeed:forward': '25',
             'maxspeed:backward': '30', 'bridge': 'yes'}
    return SimpleNamespace(tags=dict(attrs, **tags), nodes=[node(8, 41), node(4, 125)])


class StationTracks(unittest.TestCase):
    def test_speeds_follow_the_canonical_node_order(self):
        (edge, speed), = connections([(4500000, 0, 1)], [way()])
        self.assertEqual(EDGE.unpack(edge), (4, 8, 125, 4500000, 41, 4500000, SIDING | 16 | 1))
        self.assertEqual(SPEED.unpack(speed), (30, 25, 0))

    def test_restrict_the_private_graph(self):
        self.assertFalse(list(connections([(4500000, 900000, 1)], [way()])))
        excluded = [way(service='yard'), way(usage='industrial'), way(passenger_lines='0'),
                    way(service='crossover'), way(railway='construction')]
        self.assertFalse(list(connections([(4500000, 0, 1)], excluded)))
        gap = way()
        gap.nodes.insert(1, node(7, 900000))
        self.assertFalse(list(connections([(4500000, 0, 1)], [gap])))


if __name__ == '__main__':
    unittest.main()
