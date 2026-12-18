# SPDX-License-Identifier: GPL-3.0-only
import gzip
from io import BytesIO
import json
from math import pi, sqrt
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/ridebook'))
from phone_gnss import read_session
from phone_sensor_check import gaussian_score, cross_check


def inspect(*events, windows=()):
    start = dict(type='start', schema=1, bootNs=0, requestsOnly=True)
    rows = (start,) + events + (dict(type='stop', bootNs=10**10),)
    data = gzip.compress(b''.join(json.dumps(r).encode() + b'\n' for r in rows))
    return read_session(BytesIO(data), windows=windows)


def turn(up, tilt=0):
    yield dict(type='motionStart', bootNs=0, id=1)
    for i in range(5):
        for k, scale in (('gyro', -pi/2), ('gravity', 9.81), ('accel', 10.81)):
            x, y, z = (scale*a for a in up)
            if k == 'gyro':
                x += tilt
            t = i*250_000_000
            yield dict(type='motion', sensor=k, elapsedNs=t, bootNs=t+10000000,
                       wallMs=t//1000000+10, x=x, y=y, z=z, id=1)
    yield dict(type='motionEnd', bootNs=1100000000, id=1)


class Sensors(unittest.TestCase):
    def test_network_is_dated_once_and_separate_from_gps(self):
        saved = dict(type='networkLocation', path='cache', result='fix', id=2, bootNs=2100000000,
                     mock=False, provider='network', lat=44, lon=7, accuracyM=3600,
                     utcMs=1000, elapsedNs=1000000000)
        rows = [saved, dict(saved, path='current'), dict(saved, id=3),
                dict(saved, id=4, mock=True), dict(saved, id=5, path='current', provider='gps'),
                dict(type='networkLocation', id=6, path='current', result='cancelled', bootNs=4000000000),
                dict(type='assistReply', kind=2, id=2, utcMs=3100, bootNs=3100000000)]
        report, fixes, _, _ = inspect(*rows)
        trial = report['search_sensors']
        self.assertFalse(fixes)
        self.assertEqual(trial['distinct_network_positions'], 1)
        self.assertEqual(trial['positions'][0]['age_s'], 1.1)
        self.assertEqual(trial['new_network_with_no_gps_reply_fix'], 1)
        self.assertEqual(trial['network_results']['repeat_deliveries'], 2)
        self.assertEqual(trial['network_results']['current_cancelled'], 1)
        self.assertEqual(trial['network_results']['mock_or_other_provider'], 2)
        self.assertEqual(inspect(*rows, windows=[(1000, 1100)])[0]['search_sensors']['positions'], [])

    def test_clock_matched_network_scoring_and_heading_wrap(self):
        def gps(t, heading):
            return dict(type='fix', bootNs=t+100, elapsedNs=t, utcMs=1000+t//1000000, mock=False,
                        lat=47., lon=8., accuracyM=10., bearingDeg=heading)
        a, b = gps(0, 315), gps(10**9, 45)
        saved = dict(a, type='networkLocation', path='cache', result='fix', provider='network', id=3,
                     bootNs=9*10**9, elapsedNs=500000000, utcMs=1500, accuracyM=3500.)
        rows = [a, *turn((0, 0, 1)), b, saved, dict(saved, path='current')]
        trial = inspect(*rows)[0]['search_sensors']
        self.assertEqual(trial['network_reference'], {'up_to_2s': 1})
        scores = trial['network_radius_sensitivity']['up_to_2s']
        self.assertEqual(scores['1x']['coverage_pct']['50'], 100)
        self.assertGreater(scores['2x']['mean_energy_m'], scores['1x']['mean_energy_m'])
        burst, = trial['motion']
        self.assertEqual(burst['turn_difference_deg'], 0.)
        self.assertEqual(burst['gps_turn_deg'], 90.)
        self.assertFalse(any(k in str(trial) for k in ("'lat':", "'lon':")))
        trial = cross_check([dict(a, shared=True), b], {1: saved}, [], [])
        self.assertEqual(trial['network_reference'], {'shared_gps': 1})
        trial = cross_check([a, b], {1: saved}, [], [(1650, 1800)])
        self.assertEqual(trial['network_reference'], {'excluded_interval': 1})
        trial = cross_check([b], {1: saved}, [], [])
        self.assertEqual(trial['network_reference'], {'no_bracket': 1})

    def test_isotropic_energy(self):
        score, rank = gaussian_score(0., 10.)
        self.assertAlmostEqual(score, 10*(sqrt(pi/2)-sqrt(pi)/2))
        self.assertEqual(rank, 0.)
        score, rank = gaussian_score(15.096, 10.)
        self.assertAlmostEqual(rank, .68, places=4)
        self.assertGreater(score, 5.)

    def test_signed_yaw_is_independent_of_mounting_angle(self):
        for axis in ((1, 0, 0), (0, 0, -1), (0, .6, .8)):
            m, = inspect(*turn(axis))[0]['search_sensors']['motion']
            self.assertEqual(m['right_deg'], 90)
            self.assertEqual(m['transverse_deg'], 0)
            self.assertEqual(m['acceleration_rms_mps2'], 1)
        m, = inspect(*turn((0, 0, 1), pi/4))[0]['search_sensors']['motion']
        self.assertEqual(m['transverse_deg'], 45)

    def test_breaks_and_missing_gravity(self):
        a, b = inspect(*turn((0, 1, 0)), windows=[(420, 680)])[0]['search_sensors']['motion']
        self.assertEqual((a['right_deg'], b['right_deg']), (22.5, 22.5))
        m, = inspect(*(r for r in turn((0, 1, 0)) if r.get('sensor') != 'gravity'))[0]['search_sensors']['motion']
        self.assertNotIn('right_deg', m)
        self.assertEqual(m['gyro'], 5)
        self.assertNotIn('search_sensors', inspect()[0])


if __name__ == '__main__':
    unittest.main()
