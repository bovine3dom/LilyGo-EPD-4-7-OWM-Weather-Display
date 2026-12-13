# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import sys
import unittest

tools = Path(__file__).resolve().parents[1]/'tools'
sys.path[:0] = [str(tools/'ridebook'), str(tools/'field_atlas')]
from field_book import Rails
from corridor import lonlat


class Waypoints(unittest.TestCase):
    def setUp(self):
        # A tunnel has the best XY match. A surface platform has a
        # through track. A closer platform ends at buffers.
        self.pos = {0: (-1800, 0), 1: (-500, 0), 2: (0, 0), 3: (0, 55),
                    4: (0, 18), 5: (1200, 55), 6: (2400, 55),
                    7: (1200, 0), 8: (0, 55), 9: (0, 1600)}
        edges = {(0, 1): 0, (1, 2): 1, (1, 3): 0, (1, 4): 0, (3, 5): 0,
                 (5, 6): 0, (2, 7): 1, (6, 7): 1, (8, 9): 0}
        self.rails = Rails(self.pos, edges, False, {3, 4, 5})

    def test_following_call(self):
        via = [(str(i), lonlat(*self.pos[i])) for i in (0, 2, 7, 6)]
        self.assertEqual(self.rails.route(via), [self.pos[i] for i in (0, 1, 3, 5, 6)])

    def test_reversal(self):
        calls = [({4: 18}, True)]
        self.assertEqual(self.rails.through({0: 0}, calls, {0: 0}), [0, 1, 4, 1, 0])
        self.assertEqual(self.rails.through({0: 0}, [({4: 18}, False)], {0: 0}), [])

    def test_crossing(self):
        # Nodes 3 and 8 have the same location and different tracks.
        self.assertEqual(self.rails.through({0: 0}, [({3: 55}, True)], {9: 0}), [])

    def test_approach(self):
        self.assertEqual(self.rails.through({1: 0}, [({3: 55}, False)], {6: 0}, incoming=4), [])


if __name__ == '__main__':
    unittest.main()
