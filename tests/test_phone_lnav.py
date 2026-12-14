# SPDX-License-Identifier: GPL-3.0-only
from base64 import b64decode, b64encode
from datetime import datetime, timedelta
import gzip
from importlib.util import find_spec
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/ridebook'))
from phone_lnav import (Orbit, TrackTrial, ecef, free_position, orbits, pair_check, report, rinex_orbits,
                        stationary_error, unpack, week_delta)
from badge_orbits import report as badge_report
from decode_flight import ROW, Reading
from phone_gnss import GPS_EPOCH_MS
from range_factor import C, geometric

WEEK = 2400
ROOT = 5153


def words(sub, issue=7):
    w = [0x8b0000, sub << 2] + [0]*8
    if sub == 1:
        w[2] = (WEEK % 1024) << 14
        w[6] = 255
        w[7] = issue << 16
        w[9] = (-15 & 0x3fffff) << 2
    if sub == 2:
        w[2] = issue << 16
        w[7] = (ROOT << 19) >> 24
        w[8] = (ROOT << 19) & 0xffffff
    if sub == 3:
        w[9] = issue << 16
    return w


def message(sub, issue=7, invert=True):
    data = []
    for i, bits in enumerate(words(sub, issue)):
        value = (bits ^ (0xffffff if invert else 0)) << 6
        data.append(value | (i % 2) | (3 << 30))
        invert = i % 2
    return dict(type='nav', bootNs=sub * 10**9, sv=4, status=1, messageType=257, subId=sub,
                data=b64encode(struct.pack('>10I', *data)).decode())


class Broadcast(unittest.TestCase):
    def test_badge_broadcasts(self):
        def saved(sub, issue, decoded=False):
            m = message(sub, issue)
            r = Reading._make(ROW.unpack(bytes(20) + b64decode(m['data']) + bytes(20)))
            return r._replace(kind=20, listed=m['sv'], sigma_m=sub, systems=m['status'], flags=int(decoded))
        # A collected set can span too much time to supply an orbit. Only
        # count the badge's own decode events and the final reply counters.
        early = saved(1, 5)._replace(kind=19, flags=128, scheduled_dmps=7)
        final = early._replace(flags=32, measured_dmps=7, scheduled_dmps=1, course_deg=0, delay_s=0)
        self.assertIsNone(badge_report([early])['peak_usable_orbits'])
        legacy = badge_report([final])
        self.assertEqual((legacy['reported_subframes'], legacy['saved_subframes']), (7, 0))
        data = [early, None, saved(3, 5), saved(1, 5), saved(2, 5, True),
                saved(3, 6), saved(2, 6), saved(1, 6), saved(1, 7)._replace(systems=0), final]
        got = badge_report(data)
        self.assertEqual((got['windows'], got['peak_usable_orbits'], got['invalid_subframes']), (1, 1, 1))
        self.assertEqual(got['broadcasts'], [
            dict(gps='G04', issue=5, seen=[1, 2, 3], decoded_on_badge=True),
            dict(gps='G04', issue=6, seen=[1, 2, 3], decoded_on_badge=False)])

    def test_omit_break_from_ranges_and_reference(self):
        obs = [(30, 1, 20000000, (19000000, 0, 0)), (30, 2, 20000000, (0, 19000000, 0))]
        with patch('phone_lnav.orbits', return_value={}), \
                patch('phone_lnav.reference', return_value={1999: (0, 0, 0)}), \
                patch('phone_lnav.epochs', return_value=[(1999, obs), (2000, obs), (None, obs)]):
            r = report(None, windows=[(1000, 2000)])
            self.assertEqual(r['epochs_with_geometry_pair'], 1)
            self.assertEqual(r['clock_removed_rms_at_phone_fix_m']['n'], 0)

    @unittest.skipUnless(find_spec('numpy'), 'numpy is optional')
    def test_track_trial_reference_filters_and_spacing(self):
        class Line:
            d = [0, 500]
            @staticmethod
            def point(chain):
                return chain/111320, 0
        trial = TrackTrial(Line(), 80)
        obs = [(30, 1, 20000000, (19000000, 0, 0)), (30, 2, 20000000, (0, 19000000, 0))]
        rows = [dict(type='fix', utcMs=t, lon=Line.point(s)[0], lat=0, ellipsoidM=80,
                     accuracyM=accuracy, mock=False)
                for t, s, accuracy in [(1000, 100, 26), (2000, 850, 5), (3000, 300, 25),
                                       (12499, 300, 5), (12500, 300, 5)]]
        with tempfile.TemporaryDirectory() as d:
            path = Path(d)/'fixes.gz'
            path.write_bytes(gzip.compress(b''.join(json.dumps(r).encode()+b'\n' for r in rows)))
            with patch('phone_lnav.epochs', return_value=[(r['utcMs'], obs) for r in rows]):
                r = report(path, trial, max_accuracy_m=25, max_distance_m=120, interval_s=9.5)
        self.assertEqual(r['epochs_with_geometry_pair'], 5)
        self.assertEqual(r['clock_removed_rms_at_phone_fix_m']['n'], 4)
        self.assertEqual(r['known_line']['along_track_disagreement_m']['strongest_2']['n'], 2)

    def test_pair_sensitivity(self):
        ref = ecef(0, 0, 0)
        # Opposite horizons on the local north axis give 2 m of range
        # difference per metre of northward motion, 0 for eastward motion.
        obs = [(30, 1, 20000017, (ref[0], 0, 20000000)), (29, 2, 20000000, (ref[0], 0, -20000000))]
        self.assertEqual(pair_check(obs, ref), dict(pair_residual_m=17, max_horizontal_change_m_per_km=2000))

    @unittest.skipUnless(find_spec('numpy'), 'numpy is optional')
    def test_free_position_uses_only_range_differences(self):
        from math import dist
        reference = dict(lon=0, lat=0, ellipsoidM=50)
        true = ecef(0, 0, 50)
        sites = [(26500, 0, 0), (15000, 21000, 4000), (12000, -23000, 6000),
                 (21000, -10000, 12000), (16000, 7000, -19000)]
        obs = []
        for i, site in enumerate(sites):
            xyz = tuple(v*1000 for v in site)
            obs.append((32, i+1, geometric(true, xyz, 'transmit-ecef')-22000000, xyz))
        self.assertLess(dist(true, free_position(obs)[0]), .001)
        self.assertIsNone(free_position(obs[:4]))
        self.assertIsNone(free_position(obs[:1]*5))
        displaced = stationary_error(obs, dict(reference, ellipsoidM=25))
        self.assertEqual(displaced['horizontal_m'], 0)
        self.assertEqual(displaced['vertical_m'], 25)
        self.assertEqual(stationary_error(obs[:2], reference), dict(pair_residual_m=0))

    def test_polarity_pad_and_health(self):
        for sub in (1, 2, 3):
            for inv in (False, True):
                self.assertEqual(unpack(message(sub, invert=inv)), (sub, 7, words(sub)))
        for change in (dict(status=0), dict(messageType=1537), dict(data=''), dict(subId=2)):
            self.assertIsNone(unpack(dict(message(1), **change)))

    def test_issue_age_and_week(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d)/'synthetic.gz'
            def write(*rows):
                path.write_bytes(gzip.compress(b''.join(json.dumps(r).encode()+b'\n' for r in rows)))
                return orbits(path)
            self.assertFalse(write(message(1), message(2), message(3, 5)))
            self.assertFalse(write(message(1), message(2), dict(message(3), bootNs=9000*10**9)))
            e, = write(message(1), message(2), message(3), message(3))[4]
            self.assertTrue(e.valid(WEEK, 7200))
            self.assertFalse(e.valid(WEEK, 7201))
            self.assertFalse(e.valid(WEEK+1, 1))
            self.assertEqual(week_delta(604798), -2)
            self.assertEqual(week_delta(-604797), 3)

    def test_relative_epoch_with_external_orbits(self):
        def fields(v):
            return ''.join(f'{x:19.12E}' for x in v).replace('E', 'D')

        def record(sv, *, health=0):
            date = datetime(1980, 1, 6)+timedelta(weeks=WEEK)
            first = f'G{sv:02} {date:%Y %m %d %H %M %S}' + fields([sv*1e-6, 0, 0])
            rows = [[1, 0, 0, 0], [0, 0, 0, ROOT], [0, 0, 0, 0], [0, 0, 0, 0],
                    [0, 1, WEEK, 0], [2, health, 0, 257], [0, 4]]
            return first+'\n'+''.join('    '+fields(v)+'\n' for v in rows)

        with tempfile.TemporaryDirectory() as d:
            nav = Path(d)/'brdc.rnx.gz'
            head = '     3.05           NAVIGATION DATA     MIXED\n    END OF HEADER\n'
            data = head+record(1)+record(2)+record(3, health=1)
            nav.write_bytes(gzip.compress(data.encode()))
            orbs = rinex_orbits(nav)
            self.assertEqual(set(orbs), {1, 2})
            self.assertFalse(orbs[1][0].valid(WEEK+1024, 1))
            self.assertTrue(orbs[1][0].valid(WEEK, 1))
            # Identical orbits, clocks 1 microsecond apart. A correct
            # transmit-time difference cancels the 300 m satellite clock error.
            t = GPS_EPOCH_MS+WEEK*604800000-18000+10075
            signals = [dict(system=1, sv=i, state=16399, code='C', hz=1575420000, offsetNs=-4,
                            txNs=10**10+1000*i, txSigmaNs=25, cn0=26) for i in (1, 2)]
            raw = dict(type='raw', signals=signals, clock=dict(timeNs=10, discontinuities=3, leapS=18), wallMs=t)
            fix = dict(type='fix', ellipsoidM=60, mock=False, lat=0, lon=0, utcMs=t+600000)
            log = Path(d)/'session.gz'
            log.write_bytes(gzip.compress(b''.join(json.dumps(r).encode()+b'\n' for r in (raw, raw, fix))))
            self.assertEqual(report(log)['epochs_with_geometry_pair'], 0)
            r = report(log, rinex=nav, stationary=True)
            self.assertEqual(r['epochs_with_geometry_pair'], 1)
            self.assertEqual(r['clock_removed_rms_at_phone_fix_m']['n'], 0)
            self.assertEqual(r['stationary_hypothesis']['absolute_range_difference_residual_m']['median'], 0)
            nav.write_bytes(gzip.compress((head+record(1)[:-60]).encode()))
            with self.assertRaises(ValueError):
                rinex_orbits(nav)

    def test_circular_equatorial_orbit_and_clock(self):
        e = Orbit.from_words(*(words(i) for i in (1, 2, 3)))
        x, bias = e.transmit(e.af0-e.tgd)
        self.assertAlmostEqual(bias, -14 * C * 2**-31)
        self.assertEqual(x, (ROOT**2, 0, 0))

    @unittest.skipUnless(find_spec('numpy'), 'numpy is optional')
    def test_track_trial_clock_offset(self):
        class Line:
            d = [0, 500]
            @staticmethod
            def point(chain):
                return chain/111320, 0
        trial = TrackTrial(Line(), 80)
        receiver = ecef(*Line.point(325), 80)
        for offset in (-34000, 175000):
            obs = [(30, i, geometric(receiver, sv, 'transmit-ecef')+offset, sv)
                   for i, sv in enumerate([(19900000, 15200000, 0), (20000000, -14100000, 0),
                                           (21900000, 0, 14600000)], 1)]
            estimates = trial.estimate(obs)
            self.assertTrue(all(v == 325 for v in estimates.values()))
            trial.score(estimates, ecef(*Line.point(310), 80))
        scores = trial.result()['along_track_disagreement_m']
        self.assertEqual(scores['strongest_2']['median'], 15)
        self.assertEqual(scores['all']['n'], 2)


if __name__ == '__main__':
    unittest.main()
