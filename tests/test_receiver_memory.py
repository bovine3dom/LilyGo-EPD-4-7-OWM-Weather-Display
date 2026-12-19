# SPDX-License-Identifier: GPL-3.0-only
import unittest

from receiver_memory import Memory, pair_residuals


class LagTests(unittest.TestCase):
    def test_separate_legs_missing_and_same_epoch(self):
        m = Memory()
        m.add((0, 'a'), 0, (1,))
        m.add((0, 'a'), 0, (3,))
        m.add((0, 'a'), 1000, (-1,))
        m.add((1, 'a'), 2000, (10,))
        m.add((1, 'a'), 62000, (20,))
        result = m.report()
        self.assertEqual(result['epochs'], 4)
        self.assertEqual(result['lags'][1]['rho'], -1)
        self.assertEqual(result['lags'][1]['paired_weight'], 1)
        self.assertNotIn(60, result['lags'])

    def test_identity_change_and_empty_survey(self):
        a, b = Memory(), Memory()
        for i in range(10):
            a.visibility(0, i*1000, [i%2])
            b.visibility(0, i*1000, [] if i%2 else [7])
        self.assertEqual(a.report()['lags'][1]['rho'], -1)
        self.assertEqual(b.report()['lags'][6]['rho'], 1)

    def test_common_clock_and_order_cancel(self):
        group = [(11, 4, 22345, (3., 1., 0.)), (33, 2, 12345, (1., 1., 0.))]
        p = (1., 0., 0.)
        a = dict(pair_residuals(group, p))
        b = dict(pair_residuals([(cn, sv, r+999, v) for cn, sv, r, v in reversed(group)], p))
        self.assertAlmostEqual(a[4, 2], b[4, 2])
