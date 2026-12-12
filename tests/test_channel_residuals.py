# SPDX-License-Identifier: GPL-3.0-only
import math
import sys
from pathlib import Path
from types import SimpleNamespace
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/ridebook'))
from acquisition import Epoch
from channel_residuals import ResidualAudit, sensitivity


def epoch(seconds, values=(1., 5.), system='gps', state=3, ref=6370000., signal=25, window=0):
    sols = dict(position_state=state, used=5 if state == 7 else 0, ecef_m=(ref, 0, 0))
    sats = [dict(sv=i+1, prediction_flags=0xc0, tracking=1, cn_dbhz=signal,
                 residual_m=v, elevation_deg=45, azimuth_deg=90+i*180) for i, v in enumerate(values)]
    return Epoch(seconds, int(seconds*1000), {'sol': sols, system: dict(satellites=sats)}, window=window)


class Channels(unittest.TestCase):
    def test_difference_cancels_the_common_clock(self):
        audit = ResidualAudit()
        audit.visit([epoch(0), epoch(65, system='glo'), epoch(130, (11, 15), signal=30),
                     epoch(260, (11, 22)), epoch(390, state=7)])
        result = audit.summary()
        gps = result['gps:held']
        self.assertEqual(gps['repeat_pairs'], 2)
        self.assertEqual(gps['identical_difference'], 1)
        self.assertEqual(gps['signal_changed'], 2)
        self.assertEqual(gps['change_over_10cm'], 1)
        self.assertNotIn('repeat_pairs', result['gps:3D'])
        self.assertNotIn('repeat_pairs', result['glo:held'])

    def test_boundaries(self):
        for other in (epoch(120, ref=6370001), epoch(120, window=1), epoch(120, state=1),
                      epoch(120, system='glo'), epoch(120, state=7), epoch(1200)):
            audit = ResidualAudit()
            audit.visit([epoch(0), other])
            audit.visit([epoch(250)])
            self.assertNotIn('repeat_pairs', audit.summary()['gps:held'])
        audit = ResidualAudit()
        audit.visit([epoch(0), epoch(60, system='glo', state=7), epoch(120)])
        self.assertNotIn('repeat_pairs', audit.summary()['gps:held'])

    def test_duplicates_invalid_and_untracked_signals(self):
        for field, value in (('sv', 2), ('tracking', 0), ('cn_dbhz', 0),
                             ('prediction_flags', 0xd0), ('residual_m', float('nan'))):
            e = epoch(0)
            e.parts['gps']['satellites'][0][field] = value
            audit = ResidualAudit()
            audit.visit([e])
            self.assertNotIn('pair_epochs', audit.summary()['gps:held'])

    def test_orientation_is_hypothetical(self):
        e = epoch(15, (0, 0), state=1)
        a, b = e.parts['gps']['satellites']
        self.assertAlmostEqual(sensitivity(a, b, (1, 0)), math.sqrt(2))
        self.assertAlmostEqual(sensitivity(a, b, (-1, 0)), math.sqrt(2))
        self.assertAlmostEqual(sensitivity(a, b, (0, 1)), 0.)
        for direction, factor in (((1, 0), 1.), ((0, 1), None)):
            plan = SimpleNamespace(calls=[(0, 60)], point=lambda t: tuple(x*t*.0001 for x in direction))
            audit = ResidualAudit()
            audit.visit([epoch(0), e, epoch(70)], plan, 5)
            item = audit.summary()['gps:input']
            self.assertEqual(item['all_zero_epochs'], 1)
            model = item['hypothetical_flat_track']
            self.assertEqual(model['median_finite_noise_factor'], factor)
            self.assertEqual(model['singular'], int(factor is None))
        a['elevation_deg'] = -5
        self.assertIsNone(sensitivity(a, b, (1, 0)))


if __name__ == '__main__':
    unittest.main()
