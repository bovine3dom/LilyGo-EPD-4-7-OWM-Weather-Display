# SPDX-License-Identifier: GPL-3.0-only
import unittest

from receiver_memory import Memory, pair_residuals, differences, ecef_velocity, rate_errors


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

    def test_doppler_clock_and_velocity(self):
        class Orbit:
            toe = 0

            def valid(self, week, tow):
                return week == 12 and tow == 0

            def transmit(self, tow):
                return (0., 2e7 + 100*tow, 0.), 3*tow

        v = ecef_velocity(dict(lat=0, lon=0, bearingDeg=90, speedMps=20))
        self.assertAlmostEqual(v[1], 20.)
        obs = [(35, 4, 0, (0., 2e7, 0.))]
        signals = [dict(sv=4, txNs=0, rateMps=77, rateSigmaMps=.25)]
        rates = dict(rate_errors(signals, 12, {4: [Orbit()]}, obs, (0., 0., 0.), v))
        self.assertAlmostEqual(rates[4], 0.)
        self.assertEqual(list(differences({4: 41, 5: 41}, 2)), [((5, 4), 0.)])

    def test_common_clock_and_order_cancel(self):
        group = [(11, 4, 22345, (3., 1., 0.)), (33, 2, 12345, (1., 1., 0.))]
        p = (1., 0., 0.)
        a = dict(pair_residuals(group, p))
        b = dict(pair_residuals([(cn, sv, r+999, v) for cn, sv, r, v in reversed(group)], p))
        self.assertAlmostEqual(a[4, 2], b[4, 2])
