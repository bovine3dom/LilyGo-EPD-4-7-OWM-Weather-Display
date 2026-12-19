# SPDX-License-Identifier: GPL-3.0-only
from collections import Counter, defaultdict
from pathlib import Path
from struct import unpack_from
import sys
from types import SimpleNamespace
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'ridebook'))
from darwin_progress import Law, coarsen, evaluate, legs, pack_prior, report, update
from check_darwin_bank import quantized


class Progress(unittest.TestCase):
    day = '2026-11-16'

    def setUp(self):
        self.trains = defaultdict(dict)
        self.points = defaultdict(dict)
        self.a = dict(tpl='A', ptd='10:00', dep={'at': '10:03'})
        self.b = dict(tpl='B', pta='10:10', ptd='10:11', arr={'at': '10:15'}, dep={'at': '10:17'})
        self.c = dict(tpl='A', pta='10:20', arr={'at': '10:24'})
        self.point = dict(tpl='J', wtp='10:15:30', **{'pass': {'at': '10:22'}})

    def send(self, location):
        update(self.trains, self.day, dict(ssd=self.day, rid='R', Location=location), self.points)

    def test_partial_updates_revisit_and_withdrawal(self):
        self.send([self.c, self.a, self.b])
        self.send(dict(self.a, dep={'et': '10:12'}))
        self.assertEqual(list(legs(self.trains, Counter())), [(10, 3, None, 2), (9, 6, 3, -2)])
        self.send(dict(self.b, arr={'atRemoved': 'true', 'at': '10:15'}))
        self.assertEqual(list(legs(self.trains, Counter())), [(9, 6, 3, -2)])
        self.send(dict(self.b, can='true'))
        self.assertEqual(list(legs(self.trains, Counter())), [])

    def test_point_selected_by_schedule_without_next_actual(self):
        self.send([self.a, self.b, dict(self.c, arr={'et': '10:29'}), self.point])
        self.send(dict(tpl='K', wtp='10:14', **{'pass': {'at': '10:19'}}))
        self.assertEqual(list(legs(self.trains, Counter(), self.points)), [(4.5, 6, 3, .5)])
        self.send(dict(self.point, **{'pass': {'atRemoved': True}}))
        stats = Counter()
        self.assertEqual(list(legs(self.trains, stats, self.points)), [])
        self.assertEqual(stats['incomplete'], 1)

    def test_missing_calls_still_separate_legs(self):
        self.send([self.a, dict(self.b, arr={'et': '10:09'}, dep={'et': '10:11'}), self.c])
        stats = Counter()
        self.assertEqual(list(legs(self.trains, stats)), [])
        self.assertEqual(stats['incomplete'], 2)
        self.send(dict(self.b, arr={'at': '10:02'}, dep={'at': '10:20'}))
        self.assertEqual(list(legs(self.trains, stats)), [(9, 9, 6, -5)])
        self.assertEqual(stats['reversed'], 1)

    def test_exact_discrete_energy_and_randomized_coverage(self):
        law = Law({-2: 1, .5: 3, 5: 2})
        outcomes = [-2, .5, .5, .5, 5, 5]
        spread = sum(abs(x-y) for x in outcomes for y in outcomes)/72
        for y in [-12, -2, 0, .5, 3, 5, 17]:
            self.assertAlmostEqual(law.score(y)[0], sum(abs(x-y) for x in outcomes)/6-spread)
        for i, level in enumerate((.5, .8, .9, .95), 1):
            self.assertAlmostEqual(sum(law.score(x)[i] for x in outcomes)/6, level)
        self.assertEqual(Law({1: 25}).score(10)[0], 9)

    def test_coarse_departures_keep_target_delay(self):
        data = {(10, 4, 2, 1): 3, (10, -3, None, 2.5): 4, (10, 3, 3, 2): 5}
        self.assertEqual(coarsen(data, 1), data)
        self.assertEqual(coarsen(data, 5), {(10, 5, 5, 0): 8, (10, -5, None, 4.5): 4})
        with self.assertRaises(ValueError):
            coarsen(data, 2)

    def test_prior_keeps_half_minutes_tails_and_missing_history(self):
        data = {(2, -1, -3, -1.5): 254, (2, -1, None, 123): 255, (60, 30, None, 7): 200000}
        blob = pack_prior(data, 'pass', 1)
        self.assertEqual(unpack_from('<4sHH', blob), (b'DP01', 1, 1))
        offsets = unpack_from('<392I', blob, 8)
        start = 8+392*4
        self.assertEqual(start+offsets[-1], len(blob))
        def decode(i):
            at, end = offsets[i:i+2]
            row = {}
            while at < end:
                y, n = unpack_from('<hB', blob, start+at)
                at += 3
                if n == 255:
                    n, = unpack_from('<I', blob, start+at)
                    at += 4
                row[y/2] = n
            self.assertEqual(at, end)
            return row
        self.assertEqual(decode(0), {-1.5: 254, 123: 255, 7: 200000})
        self.assertEqual(decode(1), decode(7))
        self.assertEqual(decode(55), {-1.5: 254})
        self.assertEqual(decode(56), {})
        self.assertEqual(decode(61), {123: 255})
        self.assertEqual(decode(390), {7: 200000})
        self.assertEqual(blob, pack_prior(dict(reversed(list(data.items()))), 'pass', 1))

    def test_condense_on_report_clock(self):
        law = quantized([0., .5, 1.], [-1., 1., 1.], .5)
        self.assertEqual(law.outcomes, [-1., -.5, 0., .5, 1.])
        self.assertEqual(law.cdf, [0., .0625, .1875, .3125, .4375, 1.])
        with self.assertRaises(ValueError):
            quantized([0., 1.], [1., -1.], 1.)

    def test_known_history_control(self):
        data = {(10, 5, 4, -2): 8, (10, 5, -2, 3): 5, (10, 5, None, -1): 100}
        scores = evaluate(data, data, shrink=1)
        self.assertLess(scores['all', 'history'][0], scores['all', 'delay'][0])
        self.assertLess(scores['all', 'trend'][0], scores['all', 'history'][0])
        with self.assertRaises(ValueError):
            evaluate({}, data)

    def test_unseen_context_and_whole_day_split(self):
        scores = evaluate({(5, 1, None, -1): 3}, {(11, 40, 4, 3): 5})
        for arm in ('duration', 'delay', 'trend'):
            self.assertEqual(scores['all', arm][0], 20)
            self.assertEqual(scores['all', arm]['n'], 5)
        path = Path('arrival-2026-11-16.csv')
        for other in (path, Path('pass-2026-11-17.csv')):
            with self.assertRaises(ValueError):
                report(SimpleNamespace(train=[path], check=[other]))


if __name__ == '__main__':
    unittest.main()
