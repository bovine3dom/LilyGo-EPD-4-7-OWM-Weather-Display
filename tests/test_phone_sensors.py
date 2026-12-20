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

    def test_old_current_location_and_provider_clock_offset(self):
        request = dict(type='assistRequest', kind=2, id=1, bootNs=4_000_000_000)
        current = dict(type='networkLocation', path='current', result='fix', id=1,
                       provider='network', requestNs=4_100_000_000, bootNs=4_230_000_000,
                       elapsedNs=1_000_000_000, utcMs=10000, accuracyM=42.5)
        gps = dict(type='fix', id=1, mock=False, bootNs=9_050_000_000,
                   elapsedNs=9_000_000_000, utcMs=16900)
        trial = inspect(request, current, gps)[0]['search_sensors']
        p, = trial['positions']
        self.assertTrue(p['predates_lookup'])
        self.assertEqual((p['lookup_ms'], p['delivery_s'], p['sample_s']), (130., .23, -3.))
        self.assertEqual((p['age_s'], p['before_first_gps_s'], p['utc_minus_gps_ms']), (3.23, 4.82, 1100.))
        self.assertEqual(trial['network_reference'], {'no_bracket': 1})

    def test_opposite_turns_survive_the_burst_average(self):
        rows = [dict(type='motionStart', bootNs=0, id=1)]
        for t in (0, 2_000_000_000, 4_000_000_000, 6_000_000_000):
            for sensor, z in [('gyro', -1 if t < 3_000_000_000 else 1), ('gravity', 9.81), ('accel', 10.81)]:
                rows.append(dict(type='motion', sensor=sensor, elapsedNs=t, bootNs=t, wallMs=t//1000000,
                                 x=0, y=0, z=z, id=1))
        m, = inspect(*rows)[0]['search_sensors']['motion']
        a, b = m['segments']
        self.assertAlmostEqual(a['right_deg'], 2.5*180/pi, places=3)
        self.assertEqual(a['right_deg'] + b['right_deg'], m['right_deg'])
        self.assertEqual(a['end_ns'], b['start_ns'])
        self.assertEqual(b['gyro_max_gap_s'], 2.)
        self.assertEqual(b['acceleration_rms_mps2'], 1.)
        self.assertEqual(b['gps_reference'], 'no_bracket')

    def test_continuous_sensor_rollover_and_callback_time(self):
        rows = [dict(type='motionStart', bootNs=0, id=-1)]
        for i in range(1301):
            t = i*100_000_000
            for sensor, z, lag in [('gyro', -.1, 200_000), ('accel', 9.81, 400_000), ('gravity', 9.81, 800_001)]:
                rows.append(dict(type='motion', sensor=sensor, elapsedNs=t, bootNs=t+lag,
                                 wallMs=(t+lag)//1000000, x=0, y=0, z=z, id=-1))
        rows.append(dict(type='motionEnd', bootNs=t+1_000_000, id=-1))
        chunks = inspect(*rows)[0]['search_sensors']['motion']
        self.assertEqual(len(chunks), 3)
        parts = [s for c in chunks for s in c['segments']]
        self.assertEqual((parts[0]['start_ns'], parts[-1]['end_ns']), (0, t))
        self.assertTrue(all(a['end_ns'] == b['start_ns'] for a, b in zip(parts, parts[1:])))
        self.assertAlmostEqual(sum(s['right_deg'] for s in parts), 13*180/pi, delta=.003)
        self.assertTrue(all(s['ready_ns'] >= s['end_ns']+800001 for s in parts))
        self.assertTrue(all(s['acceleration_rms_mps2'] == 0 for s in parts))

    def test_vibration_and_horizontal_acceleration_ignore_orientation(self):
        def measure(upside):
            rows = [dict(type='motionStart', bootNs=0, id=1)]
            for i in range(76):
                t = i*40_000_000
                for name, a in [('gyro', (0., 0., 0.)), ('gravity', (0., 0., 9.81)),
                                ('accel', (.5, .1*(-1)**i, 9.81))]:
                    x, y, z = (a[2], a[1], -a[0]) if upside else a
                    rows.append(dict(type='motion', sensor=name, elapsedNs=t, bootNs=t+100_000,
                                     wallMs=t//1000000, x=x, y=y, z=z, id=1))
            return inspect(*rows)[0]['search_sensors']['motion'][0]['segments'][0]
        a, b = measure(True), measure(False)
        for part in (a, b):
            self.assertEqual(part['horizontal_mps2'], .5)
            self.assertAlmostEqual(part['vibration_mps2'], .1*2**.5, places=5)
            self.assertEqual(part['accel_max_gap_s'], .04)
            self.assertGreaterEqual(part['ready_ns'], part['end_ns']+100_000)

    def test_clock_gap_does_not_create_turns_in_sleep(self):
        events = list(turn((0, 0, 1)))
        later = [dict(r, elapsedNs=r['elapsedNs']+3_600_000_000_000, bootNs=r['bootNs']+3_600_000_000_000,
                      wallMs=r['wallMs']+3_600_000) for r in events[1:-1]]
        a, b = inspect(*events[:-1], *later, events[-1])[0]['search_sensors']['motion']
        self.assertEqual([a['right_deg'], b['right_deg']], [90, 90])
        self.assertFalse(a['complete'])
        self.assertTrue(b['complete'])

    def test_one_missing_stream_breaks_the_integral(self):
        for missing in ('gyro', 'gravity'):
            rows = [dict(type='motionStart', id=-1, bootNs=0)]
            for i in range(13):
                t = i*500_000_000
                for sensor, z in [('gyro', -1), ('gravity', 9.81), ('accel', 9.81)]:
                    if sensor == missing and 2 < i < 10:
                        continue
                    rows.append(dict(type='motion', id=-1, sensor=sensor, elapsedNs=t,
                                     bootNs=t, wallMs=t//1000000, x=0, y=0, z=z))
            a, b = inspect(*rows)[0]['search_sensors']['motion']
            self.assertEqual(a['end_ns'], 1_000_000_000)
            self.assertGreaterEqual(b['start_ns'], 5_000_000_000)
            self.assertLessEqual(b['gyro_max_gap_s'], .5)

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
