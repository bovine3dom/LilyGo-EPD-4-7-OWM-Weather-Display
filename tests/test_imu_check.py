# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'ridebook'))
from imu_check import Reference, audit, compare, contrast, outages, summary


S = 1_000_000_000


def fix(t, **extra):
    return dict(elapsedNs=t*S, utcMs=t*1000, speedMps=20-t/2, bearingDeg=(356+t*2) % 360, **extra)


def sample(t, **extra):
    s = dict(start_ns=t, end_ns=t+3*S, right_deg=6., transverse_deg=1.,
             gyro_max_gap_s=.04, gravity_max_gap_s=.05, vibration_mps2=.2, horizontal_mps2=.1)
    return dict(s, **extra)


class MotionChecks(unittest.TestCase):
    def test_fractional_endpoints_across_north(self):
        s = sample(S//2)
        ref = Reference([fix(t) for t in range(5)], [])
        result = compare(ref, s, 0, 5000)
        self.assertEqual((result['turn'], result['change'], result['state']), (6., -.5, 'moving'))
        self.assertEqual(compare(ref, s, 0, 4000), 'boundary')
        ref.gps[S]['shared'] = True
        self.assertEqual(compare(ref, s, 0, 5000), 'shared_gps')
        self.assertEqual(compare(ref, sample(3*S), 0, 7000), 'no_bracket')

    def test_coverage_and_sensor_bands(self):
        fixes = [fix(t, shared=t == 7) for t in range(11)]
        chunks = [dict(segments=[sample(0), sample(3*S, transverse_deg=10, right_deg=-6),
                                 sample(6*S), sample(9*S, end_ns=10*S)])]
        report = audit(fixes, chunks, [(0, 11000)])
        self.assertEqual(report['counts'], dict(segments=4, paired=2, shared_gps=1, short=1))
        groups = report['groups']['all']
        self.assertEqual(groups['any']['bends'], 2)
        self.assertEqual(groups['low_tilt']['same_sign'], 1)
        self.assertEqual(groups['high_tilt']['same_sign'], 0)
        self.assertEqual(groups['any']['p90_error_deg'], 12)
        self.assertNotIn('auc', groups['any']['moving_vs_stopped'])

    def test_vibration_contrast_handles_ties_and_separates_model_bias(self):
        self.assertEqual(contrast([.1, None, .2], [.1])['auc'], .75)
        rows = [dict(state='stopped', vibration=v) for v in (.01, .05)]
        rows += [dict(state='moving', vibration=.2, horizontal=h, change=a)
                 for a, h in [(-.4, .05), (0., .1), (.4, .3)]]
        result = summary(rows)
        self.assertEqual(result['stopped_favours_30_mps'], 1)
        self.assertEqual(result['moving_vs_stopped']['auc'], 1)
        self.assertEqual(result['brake_vs_steady']['auc'], 0)
        self.assertEqual(result['accelerate_vs_steady']['auc'], 1)

    def test_outage_integral_needs_continuous_coverage(self):
        gps = [fix(1, shared=True), dict(fix(32), bearingDeg=20, speedMps=15)]
        ref = Reference(gps, [])
        segs = [sample(t*S) for t in range(0, 33, 3)]
        windows = [(0, 33000)]
        self.assertEqual(compare(ref, segs[3], *windows[0]), 'gps_gap')
        result, = outages(ref, segs, windows)
        self.assertEqual(result, dict(seconds=31, covered_s=31, low_tilt_s=31, shared=True, gyro_deg=62, gps_deg=22))
        self.assertFalse(list(outages(ref, segs, [(0, 30000), (30000, 33000)])))
        gps[-1]['speedMps'] = .3
        self.assertNotIn('gps_deg', next(outages(ref, segs, windows)))
        segs[4]['gyro_max_gap_s'] = .3
        result, = outages(ref, segs, windows)
        self.assertEqual(result['covered_s'], 28)
        self.assertNotIn('gyro_deg', result)
        del segs[4]
        result, = outages(ref, segs, windows)
        self.assertNotIn('gyro_deg', result)


if __name__ == '__main__':
    unittest.main()
