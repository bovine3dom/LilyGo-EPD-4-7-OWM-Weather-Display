# SPDX-License-Identifier: GPL-3.0-only
from argparse import ArgumentTypeError
import gzip
from io import BytesIO, StringIO
import json
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/ridebook'))
from decode_flight import ROW, FIELDS, Reading
from replay_flight import train_segments
from utc_windows import instant
from phone_gnss import badge_sessions, compare, epoch_time, gps_l1, read_session, WEEK_NS, GPS_EPOCH_MS, forecast_by_age

CLOCK = dict(timeNs=10000007, fullBiasNs=-2400 * WEEK_NS, biasNs=.25,
             discontinuities=0, leapS=18, elapsedNs=4000000000)
UTC = GPS_EPOCH_MS + 2400 * 604800000 - 18000 + 10
SIGNAL = dict(sv=1, system=1, hz=1575420000, state=9, txNs=WEEK_NS-60000000,
              offsetNs=2.5, txSigmaNs=10, adrState=1, cn0=31)
START = dict(type='start', schema=1, bootNs=0, wallMs=900000)
RAW = dict(type='raw', bootNs=1000000000, clock=CLOCK, signals=[SIGNAL, dict(SIGNAL, sv=2, state=16385)])
STOP = dict(type='stop', bootNs=4000000000)


def block(*events):
    return gzip.compress(b''.join(json.dumps(e).encode() + b'\n' for e in events))


def slot(t, kind=2, **changes):
    values = dict.fromkeys(FIELDS, 0)
    values.update(tag=0x31474c52, boot=1, kind=kind, ms=t*1000, utc=t)
    values.update(changes)
    row = ROW.pack(*Reading(**values))[:-4]
    return row + zlib.crc32(row).to_bytes(4, 'little')


class Sidecar(unittest.TestCase):
    @unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'requires JDK 11 or later')
    def test_android_writer(self):
        app = Path(__file__).resolve().parents[1] / 'android/rail-sidecar'
        seconds = int(os.environ.get('SIDECAR_TEST_SECONDS', '25'))
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / 'sessions'
            subprocess.run(['javac', '--release', '11', '-d', tmp,
                            app / 'src/org/railbadge/sidecar/Session.java',
                            app / 'test/SessionProbe.java'], check=True)
            subprocess.run(['java', '-Xmx48m', '-cp', tmp, 'org.railbadge.sidecar.SessionProbe',
                            out, str(seconds)], check=True)
            finished, = out.glob('*.jsonl.gz')
            partial, = out.glob('*.jsonl.gz.part')
            with finished.open('rb') as f:
                report, fixes, times, pairs = read_session(f)
            self.assertTrue(report['closed'])
            self.assertEqual(report['duration_s'], seconds)
            self.assertEqual(report['distinct_epochs'], seconds)
            self.assertEqual(len(fixes), sum(i % 3600 < 3300 for i in range(1, seconds + 1)))
            self.assertEqual(len(times), seconds)
            self.assertEqual(times, pairs)
            with partial.open('rb') as f:
                interrupted = read_session(f)[0]
            self.assertFalse(interrupted['closed'])
            self.assertEqual(interrupted['distinct_epochs'], 10)
            if seconds >= 3600:
                print(f'{seconds} seconds: {finished.stat().st_size} compressed bytes')

    def test_private_break(self):
        self.assertEqual(instant('2026-03-20T08:30:00+01:00'), instant('2026-03-20T07:30:00Z'))
        for invalid in ('time', '2026-03-20T08:30:00', '2026-03-20T08:30:00.5Z'):
            with self.assertRaises(ArgumentTypeError):
                instant(invalid)
        events = [START]
        for s in range(3):
            events += [dict(type='fix', bootNs=s*10**9, mock=False, utcMs=UTC+1000*s,
                            elapsedNs=CLOCK['elapsedNs']+s*10**9),
                       dict(RAW, bootNs=s*10**9,
                            signals=[dict(m, txNs=(m['txNs']+s*10**9) % WEEK_NS) for m in RAW['signals']],
                            clock=dict(CLOCK, timeNs=CLOCK['timeNs']+s*10**9,
                                       elapsedNs=CLOCK['elapsedNs']+s*10**9))]
        out = StringIO()
        stats, fixes, times, pairs = read_session(BytesIO(block(*events, STOP)), epochs=out,
                                                 windows=[(UTC+1000, UTC+2000)])
        self.assertEqual(stats['omitted_raw_epochs'], 1)
        for group in (fixes, times, pairs, [json.loads(v)['utcMs'] for v in out.getvalue().splitlines()]):
            self.assertEqual(set(group), {UTC, UTC+2000})

    def test_no_training_across_break(self):
        a, b = slot(100), slot(110)
        windows = [(103000, 106000)]
        samples = {102000, 103000, 105999, 106000}
        result = compare(a+b, {}, samples, samples, windows)
        self.assertEqual(result['badge_outage_s'], 6)
        self.assertEqual(result['gps_l1_pair_s'], 2)
        for mid in (b'', slot(103, 1) + slot(104, 6), (slot(103) + slot(103, 8))*500):
            data = a+mid+b
            self.assertEqual(list(train_segments(data, windows)), [a, b])
            self.assertEqual(list(train_segments(data, [])), [data])
        self.assertEqual(list(train_segments(slot(103, 1), windows)), [])
        self.assertEqual(list(train_segments(slot(106, 1), windows)), [slot(106, 1)])

    def test_integer_week_rollover_and_fractional_bias(self):
        a, b = gps_l1(RAW)
        self.assertEqual((a['sv'], b['sv']), (1, 2))
        self.assertAlmostEqual(a['pseudorange_m'], 70000009.25 * .299792458)
        self.assertEqual(epoch_time(CLOCK, None, None), (UTC, 'receiver'))
        self.assertFalse(gps_l1(dict(RAW, clock={})))

    def test_ambiguity_frequency_constellation_duplicates(self):
        invalid = [dict(SIGNAL, sv=3, **v) for v in (
            dict(state=1), dict(state=8), dict(state=25), dict(system=6), dict(hz=1176450000),
            dict(txNs=99), dict(txNs=-1), dict(txSigmaNs=-1))]
        rows = [SIGNAL, dict(SIGNAL, cn0=35), dict(SIGNAL, cn0=41, txSigmaNs=20)] + invalid
        chosen, = gps_l1(dict(RAW, signals=rows))
        self.assertEqual(chosen['cn0'], 35)

    def test_timing_without_leap_seconds(self):
        c = CLOCK.copy()
        del c['leapS']
        fix = dict(elapsedNs=3000000000, utcMs=UTC - 1000)
        self.assertEqual(epoch_time(c, None, 18), (UTC, 'supplied_leap'))
        self.assertEqual(epoch_time(c, fix, None), (UTC, 'nearby_fix'))
        self.assertEqual(epoch_time(dict(c, elapsedNs=124*10**9), fix, None), (None, 'undated'))
        self.assertEqual(epoch_time(c, None, None), (None, 'undated'))
        self.assertEqual(epoch_time(c, fix, None, 12*10**9), (None, 'undated'))
        for clock in (c, CLOCK):
            wrong_day = dict(fix, utcMs=UTC + 86400000)
            self.assertEqual(epoch_time(clock, wrong_day, None), (None, 'clock_conflict'))

    def test_frozen_receiver_retains_one_observation_until_reset(self):
        repeated = dict(RAW, bootNs=2*10**9)
        restarted = dict(RAW, bootNs=3*10**9, clock=dict(CLOCK, discontinuities=1))
        out = StringIO()
        report, _, _, _ = read_session(BytesIO(block(START, RAW, repeated, restarted, STOP)), epochs=out)
        self.assertEqual(report['nonempty_epochs'], 3)
        self.assertEqual(report['distinct_epochs'], 2)
        self.assertEqual(report['repeated_clock_epochs'], 1)
        self.assertEqual(report['gps_l1_pair_epochs'], 2)
        self.assertEqual(report['max_epoch_gap_s'], 2)
        self.assertEqual(len(out.getvalue().splitlines()), 2)

    def test_stream_and_summary(self):
        stream = BytesIO(block(START, RAW) + block(dict(type='mark', bootNs=2*10**9),
                         dict(RAW, bootNs=3*10**9, signals=[], clock=dict(CLOCK, discontinuities=1)),
                         dict(type='fix', bootNs=3*10**9, mock=True, utcMs=UTC), STOP))
        out = StringIO()
        report, fixes, times, pairs = read_session(stream, epochs=out)
        self.assertTrue(report['closed'])
        self.assertEqual(report['duration_s'], 4)
        self.assertEqual(report['clock_changes'], 1)
        self.assertEqual(report['marks'], 1)
        self.assertEqual(report['max_epoch_gap_s'], 3)
        self.assertEqual((report['raw_callbacks'], report['nonempty_epochs']), (2, 1))
        self.assertEqual((fixes, times, pairs), ({}, {UTC}, {UTC}))
        self.assertNotIn(str(UTC), json.dumps(report))
        self.assertEqual(json.loads(out.getvalue())['clock'], CLOCK)

    def test_checkpoint_recovery_rejects_bad_crc_and_joins(self):
        partial = block(START, RAW)
        for tail in (block(RAW, STOP)[:-1], block(STOP)[:1]):
            r = read_session(BytesIO(partial + tail))[0]
            self.assertTrue(r['incomplete_tail'])
            self.assertFalse(r['closed'])
            self.assertEqual(r['raw_callbacks'], 1)
        r = read_session(BytesIO(partial))[0]
        self.assertFalse(r['incomplete_tail'] or r['closed'])
        with self.assertRaises(zlib.error):
            read_session(BytesIO(partial[:-1] + b'x'))
        for data in (b'', block(STOP), partial*2, block(START, STOP, RAW), block(dict(START, schema=0))):
            with self.assertRaises(ValueError):
                read_session(BytesIO(data))

    def test_badge_coverage_and_reference_separation(self):
        data = slot(100, x_m=3, y_m=-4) + slot(110) + slot(115, 1, receiver_tod_ms=115325, x_m=14)
        fix = dict(lon=9., lat=47.1, accuracyM=10)
        fixes = {100500: fix, 103000: fix, 110500: dict(fix, accuracyM=40), 115325: fix}
        times = {100999, 101900, 102002, 102800, 105100, 110000}
        result = compare(data, fixes, times, times - {101900})
        self.assertEqual(result['badge_outage_s'], 9)
        self.assertEqual(result['phone_fix_s'], 1)
        self.assertEqual(result['phone_raw_s'], 3)
        self.assertEqual(result['gps_l1_pair_s'], 2)
        self.assertEqual(result['gps_l1_pair_without_nearby_phone_fix_s'], 1)
        self.assertEqual(result['separation_grid_m']['both_fixes']['median'], 14)
        marker = result['separation_grid_m']['marker_during_badge_loss']
        self.assertEqual((marker['median'], marker['n']), (5, 1))

    def test_compare_disjoint_reboots(self):
        with tempfile.TemporaryDirectory() as tmp:
            a = Path(tmp)/'early.ride'
            b = Path(tmp)/'late.ride'
            a.write_bytes(slot(100) + slot(110))
            b.write_bytes(slot(115, boot=2) + slot(125, boot=2))
            with self.assertRaises(ValueError):
                badge_sessions([a, a])
            data = badge_sessions([a, b])
        times = {105000, 112000, 120000, 121000}
        fixes = {t: dict(lon=9., lat=47.1, accuracyM=25 if t < 121000 else 40) for t in times}
        result = compare(data, fixes, times, times)
        self.assertEqual(result['badge_outage_s'], 18)
        self.assertEqual(result['phone_fix_s'], 3)
        self.assertEqual(result['phone_fix_25m_s'], 2)
        self.assertEqual(result['gps_l1_pair_s'], 3)

    def test_recorded_uncertainty_after_a_pick(self):
        def marker(t, **changes):
            row = dict(flags=33, run=58, x_m=300, y_m=-400, spread_m=60, age_ms=2**32-1)
            row.update(changes)
            return slot(t, **row)
        choose = slot(100, 4, run=58, flags=1)
        data = (choose + marker(110) + marker(110, kind=11, spread_m=780)
                + marker(400, spread_m=400) + marker(700, flags=161, spread_m=0)
                + marker(710, run=86) + marker(720, utc=740) + marker(750, age_ms=2500)
                + slot(751, 5) + marker(760))
        fix = dict(lon=9., lat=47.1, accuracyM=10)
        fixes = {1000*t+500: fix for t in (110, 400, 700, 710, 740, 750, 760)}
        report = forecast_by_age(data, fixes)
        p = report['since_pick']
        self.assertEqual(list(p['running']), ['<1 min', '5 to <10 min'])
        self.assertEqual(p['running']['<1 min']['predicted_spread_m'], dict(n=1, median=60, p95=60))
        self.assertEqual(p['running']['5 to <10 min']['separation_grid_m']['median'], 500)
        self.assertEqual(p['platform']['10 to <20 min']['predicted_spread_m']['median'], 0)
        self.assertEqual(report['since_fix']['running']['<1 min']['separation_grid_m']['n'], 1)
        # Exclude an entire walking interval and all forecasts that straddle it.
        cut = forecast_by_age(data, fixes, [(110000, 399000)])
        self.assertEqual(set(cut), {'since_fix'})
        self.assertFalse(forecast_by_age(data, {110500: dict(fix, accuracyM=40)}))
        self.assertFalse(forecast_by_age(choose + bytes(ROW.size) + marker(110), fixes))
        self.assertFalse(forecast_by_age(choose + marker(110, boot=4), fixes))

    def test_card_selection_keeps_whole_key_and_observation_age(self):
        # The station was entered 70 s before the service selection.
        key = dict(line=-3, station=65536+52, run=52, date=24)
        pick = slot(100, 4, flags=17, measured_chain_or_unused_m=1, age_ms=70000, **key)
        row = dict(key, flags=33, x_m=3, y_m=-4, spread_m=500, age_ms=2**32-1)
        fixes = {1000*t+500: dict(lon=9., lat=47.1, accuracyM=10) for t in (110, 115, 120)}
        wrong = slot(115, **dict(row, station=52))
        newer = slot(120, **dict(row, age_ms=30000))
        report = forecast_by_age(pick + slot(110, **row) + wrong + newer, fixes)
        self.assertEqual(report['since_here']['running']['1 to <5 min']['separation_grid_m']['n'], 1)
        self.assertEqual(report['since_fix']['running']['<1 min']['separation_grid_m']['n'], 1)
        self.assertEqual(set(report), {'since_here', 'since_fix'})

    def test_boundaries_and_wrap(self):
        a, b = slot(100), slot(110)
        for data in (a + slot(110, quality=-1), a + slot(110, boot=2), a + slot(110, utc=0),
                     a + slot(110, utc=115), a + slot(120), a + bytes(ROW.size) + b,
                     *(a + slot(105, k) + b for k in (1, 3, 5, 12, 13))):
            self.assertFalse(compare(data, {}, set(), set())['badge_outage_s'])
        wrapped = slot(100, ms=2**32-9000) + slot(110, ms=1000)
        self.assertEqual(compare(wrapped, {}, set(), set())['badge_outage_s'], 9)


if __name__ == '__main__':
    unittest.main()
