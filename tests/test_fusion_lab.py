# SPDX-License-Identifier: GPL-3.0-only
from collections import Counter
import unittest
import zlib

from blackouts import BASE, Case, candidates, compare, losses, measurements, winner
from fusion_lab import ROW, paired, targets


def row(kind, utc, flags=0, ms=0):
    a = [0]*len(ROW.unpack(bytes(ROW.size)))
    a[:5] = [0x31474c52, 1, ms, utc, ms]
    a[9], a[26], a[27] = ms, kind, flags
    a[-1] = zlib.crc32(ROW.pack(*a)[:-4])
    return ROW.pack(*a)


class Recorded(unittest.TestCase):
    def test_forecast_schedules_only_and_late_sharing(self):
        fixes = {u: dict(lat=45, lon=9, accuracyM=3000, shared=u == 3000)
                 for u in (1000, 2000, 3000, 4000, 5000)}
        rows = [row(24, i) for i in range(1, 6)]
        rows.extend([row(24, 1), row(19, 2, 8), row(27, 4, 1), row(26, 5, 2)])
        counts = Counter()
        out = list(targets(b''.join(rows), fixes, [(0, 6000)], counts))
        self.assertEqual(len(out), 1)
        self.assertEqual(out[0][:3], (0, 0, 1000))
        self.assertGreater(out[0][-1], 1900)
        self.assertEqual((counts['exposed'], counts['repeat']), (4, 1))
        with self.assertRaises(ValueError):
            list(targets(rows[0]+bytes(80), fixes, [], Counter()))

    def test_pairwise_comparisons_survive_missing_arm(self):
        data = ['Recorded all 2 3000 1000 0 42 .6', 'Recorded no-badge 2 3000 -1 missing',
                'Recorded no-phone 2 3000 2000 1 43 .5']
        groups, missing = paired(data)
        self.assertEqual(len(groups['all', 'complete', 'all']), 1)
        self.assertEqual(len(groups['no-phone', 'partial', '<10s']), 1)
        self.assertEqual(missing['no-badge'], 1)
        with self.assertRaises(ValueError):
            paired(data + data)


class Blackouts(unittest.TestCase):
    def test_plan_and_guard(self):
        settings = list(candidates(19, 867))
        self.assertEqual(settings[0], BASE)
        self.assertEqual(len(settings), 34)
        self.assertEqual(settings, list(candidates(19, 867)))
        self.assertTrue(all(x[3] <= x[4] for x in settings))
        self.assertEqual(winner({0: (1, .1), 1: (.5, .15), 2: (.9, .09)}), 2)

    def test_fair_coverage_and_no_future_inputs(self):
        data = [f'Gap 1 {i} 1000 30 0 31000 31000 cruise {status}' for i, status in
                enumerate(['0 30 .5', '0 20 .5', '1 10 .5', 'missing'])]
        samples, totals = measurements(data, 4)
        self.assertEqual(totals['missing_3'], 1)
        self.assertEqual(set(losses(samples, 4)), {0, 1})
        self.assertEqual(winner(losses(samples, 4)), 1)
        self.assertEqual(len(compare(samples, 2)[0]['phone', 'partial', '30s']), 1)
        for bad in (data[:-1], data+data, [s.replace('31000 cruise', '1 cruise') for s in data]):
            with self.assertRaises(ValueError):
                measurements(bad, 4)

    def test_each_horizon_has_one_vote_and_badge_is_held_out(self):
        samples = {}
        for i in range(10):
            samples[Case(0, i, 30, 'phone', i, 30000, 'still')] = {0: (0, 100, .1), 1: (0, 50, .1)}
        samples[Case(0, 0, 60, 'phone', 0, 60000, 'moving')] = {0: (0, 50, .1), 1: (0, 100, .1)}
        samples[Case(0, 0, 60, 'badge', 0, 60000, 'moving')] = {0: (0, 999, .8), 1: None}
        self.assertEqual(losses(samples, 2)[1][0], 1.25)


if __name__ == '__main__':
    unittest.main()
