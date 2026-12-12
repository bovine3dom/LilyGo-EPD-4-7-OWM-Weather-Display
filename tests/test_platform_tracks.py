# SPDX-License-Identifier: GPL-3.0-only
from math import dist
from pathlib import Path
import sys
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from field_alignment import RailPath
from platform_tracks import Network


class PlatformTracks(unittest.TestCase):
    def setUp(self):
        net = self.net = Network()
        def node(k, x, y):
            net.xy[k] = (x, y)
            net.ids[x, y].add(k)
        def edge(a, b, gauge='1435', ref=None):
            d = dist(net.xy[a], net.xy[b])
            net.adj[a].append((b, gauge, d))
            net.adj[b].append((a, gauge, d))
            if ref:
                net.refs[0, 0].append((a, b, ref))
        node(1, -1400, 0)
        node(2, 1400, 0)
        node(3, -300, 0)
        node(4, 300, 0)
        edge(1, 3)
        edge(4, 2)
        for k, y, gauge in ((10, 0, '1435'), (20, 10, '1435'), (30, 20, '1000'), (40, 30, '1435')):
            node(k, -100, y)
            node(k+1, 100, y)
            edge(3, k, gauge)
            edge(k, k+1, gauge, str(k))
            if k != 40:
                edge(k+1, 4, gauge)
        # Another level at the same XY coordinates has different node IDs.
        node(90, -100, 0)
        node(91, 100, 27)
        edge(90, 91, ref='90')

    def test_through(self):
        for direction in (1, -1):
            path = RailPath('through',[(-1400*direction,0,0),(0,0,1400),(1400*direction,0,2800)])
            _, tracks = self.net.tracks(path, 1400)
            self.assertEqual([r for _,r,_,_ in tracks], ['10','20'][::direction])
            self.assertTrue(all(ext == (100, 0, 100, 0) for _,_,_,ext in tracks))

    def test_terminal(self):
        path = RailPath('terminus',[(-1400,0,0),(0,0,1400)])
        _, tracks = self.net.tracks(path, 1400)
        self.assertEqual([r for _,r,_,_ in tracks], ['10','20','40'])

    def test_extension(self):
        from collections import defaultdict
        links = defaultdict(set)
        self.net.xy.update({12: (130, 1), 13: (150, 25), 14: (160, -1)})
        links['10', 11].add(12)
        links['10', 12].add(13)
        def extent():
            return self.net.extension(links, (0, 0), (1, 0), 10, 11, '10')
        self.assertEqual(extent(), (100, 0, 130, 1))  # bend
        links['10', 11].add(14)
        self.assertEqual(extent(), (100, 0, 100, 0))  # fork


if __name__ == '__main__':
    unittest.main()
