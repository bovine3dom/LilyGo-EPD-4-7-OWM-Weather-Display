# SPDX-License-Identifier: GPL-3.0-only
import gzip
from io import BytesIO
import json
from math import pi
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/ridebook'))
from phone_gnss import read_session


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
