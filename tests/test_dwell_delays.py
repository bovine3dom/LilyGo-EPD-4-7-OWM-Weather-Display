# SPDX-License-Identifier: GPL-3.0-only
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'ridebook'))
from dwell_delays import observations, residual, update


class Dwell(unittest.TestCase):
    def test_partial_reports_and_repeated_station(self):
        states = {}
        day = '2026-11-18'
        a = dict(tpl='A', pta='11:00', ptd='11:02', arr={'at': '11:06'})
        b = dict(tpl='A', pta='11:40', ptd='11:42', arr={'at': '11:43'}, dep={'et': '11:47'})

        def report(loc, date=day):
            update(states, dict(ssd=date, rid='service', Location=loc), day, 660, 960)

        report([a, b, dict(a, ptd='16:00'), dict(a, tpl='')])
        report(dict(a, tpl='D'), '2026-11-17')
        report(dict(a, arr={}, dep={'at': '11:09'}))
        report(dict(b, dep={'at': '11:47'}))
        report(dict(b, dep={'atRemoved': 'true'}))
        report(a)
        self.assertEqual(len(states), 2)
        with redirect_stdout(StringIO()) as out:
            self.assertEqual(list(observations(states)), [(6, 7, 3, 2)])
        self.assertIn("'unpaired': 1", out.getvalue())

    def test_midnight_and_reversed_reports(self):
        states = {('a', 's', 1438, 0): (1439, 2), ('b', 's', 615, 618): (622, 621)}
        with redirect_stdout(StringIO()) as out:
            self.assertEqual(list(observations(states)), [(1, 2, 3, 2)])
        self.assertIn("'reversed': 1", out.getvalue())

    def test_random_observation_weights_long_dwells_by_time(self):
        rows = [(0, 0, 2, 2), (0, 8, 10, 2), (-4, 0, 6, 2), (0, 0, 10, 10)]
        self.assertEqual(residual(rows, 0, 5)['0-4'], dict(calls=2, sample=12, still=5))
        self.assertEqual(residual(rows, 2, 5)['0-4'], dict(calls=2, sample=8, still=3))


if __name__ == '__main__':
    unittest.main()
