# SPDX-License-Identifier: GPL-3.0-only
from math import fsum
import unittest
from station_offsets import Station, cloud, compare, pairs, read, visits


def call(seq, previous, x, turn=1, leg=0):
    return f'Stop {leg} {seq} {previous} {x} 0 1 1 0 {turn} 0 Stop {seq}'


def dwell(utc, x, leg=0):
    return [f'Offset {leg} P {utc+t} {x} 0 0 12' for t in (0, 4000, 8000)]


class StationOffsets(unittest.TestCase):
    def test_reference_chosen_by_time_only(self):
        rows = [call(1, 0, 0), call(2, 1, 1000), *dwell(0, 20), *dwell(30000, 1040),
                'Offset 0 R 34000 10 5 31 7', 'Offset 0 R 35000 1038 0 0 9',
                'Offset 0 B 38001 1000 0 -1 4', 'Offset 0 B 32000 1200 15 -1 4']
        link, = pairs(visits(*read(rows)))
        _, _, prior, centre, refs = link
        self.assertEqual((prior.along, centre.along), (20, 40))
        self.assertEqual((refs['R'].along, refs['R'].sigma), (-990, 7))
        self.assertEqual(refs['B'].along, 200)
        self.assertFalse(list(visits(*read([call(1, 0, 0), *(r.replace(' P ', ' R ') for r in dwell(0, 0))]))))

    def test_each_call_counts_once_and_reversal_flips_sign(self):
        rows = [call(1, 0, 0, -1), call(4, 1, 1000), *dwell(0, 80),
                *dwell(40000, 20), *dwell(50000, 20), *dwell(80000, 1030)]
        link, = pairs(visits(*read(rows)))
        _, _, prior, centre, refs = link
        self.assertEqual((prior.along, prior.sigma), (-20, 12))
        self.assertEqual(centre.along, 30)
        self.assertEqual(refs, {})

    def test_requires_observed_adjacent_interior_calls_in_order(self):
        a, b = call(1, 0, 0), call(2, 1, 1000)
        for rows in ([a, call(3, 2, 1000), *dwell(0, 0), *dwell(30000, 1000)],
                     [a, b, *dwell(30000, 0), *dwell(0, 1000)],
                     [a, call(2, 1, 1000, leg=1), *dwell(0, 0), *dwell(30000, 1000, leg=1)],
                     [a, call(2, 1, 1000, turn=0), *dwell(0, 0), *dwell(30000, 1000)]):
            self.assertFalse(list(pairs(visits(*read(rows)))))

    def test_common_rail_extent_and_weight(self):
        stop = Station.read('Stop 0 1 0 0 0 1 1 0 1 2 0 1 0 0 20 -1 60 6 0 5 40 -2 80 0 Two tracks'.split())
        self.assertEqual(stop.name, 'Two tracks')
        self.assertEqual(stop.points(-80), [(-20, -1), (-20, 4)])
        # Tracks converge to their minimum separation before the switch.
        self.assertEqual(stop.points(80), [(30, 3), (30, 5)])
        points = cloud(stop, 0, 30)
        for k in (0, 1):
            self.assertAlmostEqual(fsum(w for _, _, w, j in points if k == j), .5)
        self.assertTrue(all(-20 <= x <= 30 for x, *_ in points))

    def test_shared_variance_keeps_receiver_error(self):
        rows = [call(1, 0, 0), call(2, 1, 1000), *dwell(0, 20), *dwell(30000, 1020)]
        (_, stop, prior, centre, _), = pairs(visits(*read(rows)))
        for fraction in (0., .5, 1.):
            row, _, _, points = compare(stop, prior, centre, fraction, 12)
            self.assertAlmostEqual(fsum(x*w for x, _, w, _ in points), 10*fraction)
            self.assertGreater(max(x for x, *_ in points), 10*fraction)
            self.assertGreater(row['radius_m'], 12)


if __name__ == '__main__':
    unittest.main()
