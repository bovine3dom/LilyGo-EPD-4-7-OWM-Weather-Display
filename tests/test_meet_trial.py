#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import struct
import sys
from types import SimpleNamespace
import unittest
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from meet_trial import Clock, audit, candidates, conflict, encode, loads, occupations, pack, profile, sections


def line(idx, xy, zero=0, day=20260101, departure=0):
    path = SimpleNamespace(xy=xy, d=[0, 1000, 2000])
    return SimpleNamespace(line_id=idx, path=path, stops=[(1, 0), (2, 2000)],
                           days=[(zero, day)], calls=[(0, 0, 0, 0), (1, 0, 120, 120)],
                           runs=[(1, departure, 0, 0, 2)])


class MeetTest(unittest.TestCase):
    def setUp(self):
        self.xy = [(0, 0), (1000, 0), (2000, 0)]
        self.edges = [(0, 1, 0), (1, 2, 0)]

    def test_local_track_count(self):
        service = line(0, self.xy)
        for offset in (0, 5, 800):
            nodes = self.xy + [(2000, offset), (0, offset)]
            self.assertFalse(list(sections([service], (nodes, self.edges+[(3, 4, 1)]))))
        self.assertFalse(list(sections([service], (self.xy, [self.edges[0]]*2))))
        # A long route around a valley and a perpendicular crossing are separate.
        nodes = self.xy + [(0, 5000), (2000, 5000), (123, -2000), (123, 2000)]
        links = self.edges+[(0, 3, 0), (3, 4, 0), (4, 2, 0), (5, 6, 0)]
        self.assertEqual(list(sections([service], (nodes, links))), [(0, (0, 1, 0, 2000))])
        service.stops.append((3, 1020))
        self.assertEqual(len(list(sections([service], (nodes, links)))), 2)
        # Exact adjacent diagonal segments share only their common point.
        xy = [(0, 0), (123, 456), (240, 900)]
        self.assertEqual(len(candidates(xy, self.edges, set(zip(xy, xy[1:])))[0]), 2)

    def test_clock_and_direction(self):
        spans = [(4, 1, 0, 1000), (5, -1, 1000, 2000)]
        c = Clock([(2000, 40, 100, 0), (1000, 200, 300, 0), (0, 600, 720, 0)])
        self.assertEqual(list(occupations(c, spans)), [(4, -1, 1, 300, 600), (5, 1, 0, 100, 200)])
        # A timing point continues the passenger leg. A missing time breaks it.
        c = Clock([(0, 0, 0, 0), (1000, 150, 150, 2), (2000, 280, 280, 0)])
        self.assertEqual(list(occupations(c, spans))[1], (5, -1, 0, 150, 280))
        c = Clock([(0, 0, 0, 0), (1000, 150, 150, 1), (2000, 280, 280, 0)])
        self.assertEqual(list(occupations(c, spans)), [])

    def test_overlap_fraction(self):
        self.assertEqual(conflict(100, 200, [(0, 100), (3800, 3940)]), 0)
        self.assertEqual(conflict(100, 200, [(200, 300)]), round(255*200/3600))
        # Two overlapping occupations, a duplicate, and one at the end of the hour.
        self.assertEqual(conflict(100, 200, [(200, 300), (200, 300), (250, 400), (3700, 3890)]),
                         round(255*400/3600))

    def test_time_profile(self):
        # Exposure has peaks at the actual crossing times. It drops to zero
        # at a later opening in the timetable, even on the same line.
        a = profile(1000, 1150, [(1300, 1450), (2200, 2350)])
        self.assertEqual(a[:6], [0, 15, 0, 0, 15, 0])
        self.assertEqual(pack(a), bytes([240, 0, 15, 0, 0, 0, 240]))
        # Both endpoints use a whole bin, including adjacent service days.
        b = profile(1000, 1150, [(850, 1000), (4750, 4900)])
        self.assertEqual(b[0], 8)
        self.assertEqual(b[-1], 8)
        self.assertEqual(pack(b)[-1], 136)

    def test_shift_control(self):
        # The timetable fits as published. An offset of five minutes puts
        # both trains here. At ten minutes the earlier train has cleared.
        report = audit({(7, 1): [(0, 300)], (7, -1): [(300, 600)]})
        self.assertEqual(report['all']['traversals'], 2)
        shifts = report['all']['overlaps_by_minutes_late']
        self.assertEqual((shifts[0], shifts[5], shifts[10]), (0, 1, 0))

    def test_shared_geometry_across_midnight(self):
        a = line(2, self.xy, departure=86300)
        b = line(1, list(reversed(self.xy)), 86400, 20260102, 200)
        c = line(3, self.xy, departure=86400)
        graph = self.xy, self.edges
        self.assertEqual(loads([a, c], graph)[0], {})
        rows, summary = loads([a, b], graph)
        self.assertEqual(summary['both_directions'], 1)
        self.assertEqual(rows, {(2, 0, 20260101): bytes([round(255*240/3600)])})
        # Another service on the identical path and clock cannot add a second vote.
        b.runs *= 2
        self.assertEqual(loads([b, a], graph)[0], rows)
        timed, _ = loads([a, b], graph, timed=True)
        table = encode(timed, 42, 75, timed=True)
        self.assertEqual(table[:4], b'MET2')
        self.assertEqual(table[23:26], bytes([1, 17, 12 << 4]))
        data = encode(rows, 42, 75)
        self.assertEqual(struct.unpack('<4sIIIBHIBB', data),
                         (b'MET1', zlib.crc32(data[8:]), 42, 75, 2, 0, 20260101, 1, 17))
        with self.assertRaises(ValueError):
            encode({(0, 0, 1): bytes(10)}, 42, 75)


if __name__ == '__main__':
    unittest.main()
