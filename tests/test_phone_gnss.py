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
from decode_flight import ROW, FIELDS, Reading, slots
from phone_link import AssistLog
from replay_flight import train_segments
from phone_forecast import commands, read_fixes, summarize
from phone_gnss import agreement, simultaneous
from utc_windows import instant
from phone_gnss import badge_sessions, compare, epoch_time, gps_l1, relative_l1, read_session, WEEK_NS, GPS_EPOCH_MS, forecast_by_age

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


class PhoneForecast(unittest.TestCase):
    @staticmethod
    def ride(*events):
        return b''.join(slot(t, kind, date=20260314, line=4, run=53, flags=1, **values)
                        for t, kind, values in events)

    @staticmethod
    def fixes(*times):
        return {t: dict(type='fix', utcMs=t, lon=8, lat=47, speedMps=4, bearingDeg=90,
                        accuracyM=15, mock=False) for t in times}

    def test_raw_comparison(self):
        fixes = self.fixes(10000, 13000, 16000, 19101)
        for f in fixes.values():
            f.update(speedMps=.25, speedSigmaMps=.3)
        row = lambda t: slot(t, 1, measured_dmps=40, sigma_m=10)
        data = row(10)+row(13)+slot(14, 5)+row(16)+row(19)
        raw = list(simultaneous(data, 0, fixes, []))
        stat = agreement(raw)['still']
        self.assertEqual((stat['n'], stat['segments'], stat['badge_at_least_3_mps']), (3, 2, 3))
        self.assertEqual(stat['lags'][3], dict(n=1, median_change_m=0, same_half_plane_pct=100))
        self.assertEqual(compare(data, fixes, set(), set())['receiver']['still'], stat)
        self.assertEqual(stat['median_speed_error_kmh'], 13.5)
        self.assertEqual(stat['within_95_pct'], 0)
        separated = list(simultaneous(data, 0, fixes, [(11000, 12000)]))
        self.assertEqual(agreement(separated)['all']['lags'], {})

    def test_select_receiver_epochs(self):
        fixes = list(self.fixes(1000, 2000, 3000, 4000, 5000).values())
        fixes[1]['mock'] = True
        fixes[2]['accuracyM'] = 40
        del fixes[3]['accuracyM']
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)/'session.gz'
            p.write_bytes(block(START, *fixes) + block(dict(fixes[0], utcMs=6000))[:-4])
            self.assertEqual(read_fixes([p], [(5000, 6000)], 25), {1000: fixes[0]})

    def test_assist_capture(self):
        f = dict(self.fixes(31000)[31000], elapsedNs=2000000000, bootNs=2050000000)
        data = block(dict(START, requestsOnly=True),
                     dict(type='assistRequest', bootNs=100000000, id=321, kind=2),
                     dict(type='burstStart', bootNs=610000000, id=321),
                     dict(type='sky', bootNs=800000000, satellites=[]),
                     RAW, dict(type='sky', bootNs=1500000000, satellites=[dict(ephemeris=True), {}]),
                     f, dict(type='burstEnd', bootNs=2200000000, id=321),
                     dict(type='assistReply', bootNs=2210000000, utcMs=31200, id=321, kind=2,
                          fixNs=f['elapsedNs'], startNs=600000000, endNs=2100000000),
                     dict(type='assistEnd', bootNs=3000000000, id=321, ack=True), STOP)
        link = AssistLog()
        report, fixes, _, _ = read_session(BytesIO(data), link=link)
        a = report['acquisition']
        self.assertTrue(a['requests_only'] and fixes[31000]['shared'])
        self.assertEqual(a['exchanges']['gps_ms'], 1500)
        self.assertEqual(a['searches'], [dict(first_listed=2, first_with_ephemeris=1, sky_s=.9,
                                              fix_s=1.45, signal_s=.4, end_s=1.5)])
        badge = slot(31, 19, flags=26, receiver_tod_ms=321, age_ms=500)
        self.assertEqual(link.deliveries(slots(badge)), dict(delivered=1, positions_forwarded=1))
        self.assertFalse(link.deliveries(slots(slot(1, 19, receiver_tod_ms=321)))['delivered'])
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)/'assist.gz'
            p.write_bytes(data)
            self.assertEqual(read_fixes([p], [], 25), fixes)
        ride = self.ride((1, 1, {}), (31, 2, {}))
        self.assertFalse(commands(ride, fixes, [], StringIO()))
        self.assertTrue(commands(ride, self.fixes(31000), [], StringIO()))
        self.assertFalse(list(simultaneous(slot(31, 1, flags=64, sigma_m=10), 1, fixes, [])))

    def test_range_overlap_is_excluded_from_forecast_labels(self):
        fixes = [dict(type='fix', bootNs=i, elapsedNs=i, utcMs=10000+i, mock=False,
                      lon=1, lat=42, accuracyM=10) for i in [3, 5, 7, 9]]
        rows = [START, dict(type='assistRequest', id=12, kind=2, bootNs=1, rawLink=True),
                fixes[0], dict(type='assistEarly', id=12, bootNs=4, fixNs=3, utcMs=10004),
                fixes[1], fixes[2], dict(type='assistReply', id=12, kind=2, bootNs=8, utcMs=10008,
                                       writes=10, skipped=0, startNs=4, endNs=6), fixes[3], STOP]
        data = block(*rows)
        _, received, _, _ = read_session(BytesIO(data))
        self.assertEqual([t for t, f in received.items() if f.get('shared')], [10003, 10005])
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)/'assist.gz'
            p.write_bytes(data)
            self.assertEqual(read_fixes([p], [], 25), received)
        _, incomplete, _, _ = read_session(BytesIO(block(*rows[:6])))
        self.assertTrue(incomplete[10005]['shared'])

    def test_acquisition_status_survives_cached_delivery(self):
        link = AssistLog()
        for i, fields in enumerate((dict(reason=4), dict(reason=0, acquisition=4, fixNs=1, cached=True),
                                    dict(reason=0, fixNs=2), dict(reason=0, acquisition=9, fixNs=3))):
            link.observe(dict(type='assistReply', id=i, kind=2, utcMs=100+i, bootNs=9+i, **fields))
        counts = link.summary()['exchanges']
        self.assertEqual(counts['acquisition_low_battery'], 2)
        self.assertEqual(counts['acquisition_acquired'], 1)
        self.assertEqual(counts['acquisition_unknown'], 1)
        self.assertEqual(counts['positions'], 3)

    def test_orbit_pause_is_separate_from_position_search(self):
        link = AssistLog()
        link.observe(dict(type='assistRequest', id=9, kind=2, seed=True, bootNs=1))
        link.observe(dict(type='assistOrbitPause', id=9, reason=3, retryMs=250, bootNs=2))
        link.observe(dict(type='assistReply', id=9, kind=2, utcMs=100, bootNs=3))
        link.observe(dict(type='assistRequest', id=10, kind=2, bootNs=4))
        link.observe(dict(type='assistOrbitPause', id=10, reason=4, retryMs=0, bootNs=5))
        link.observe(dict(type='assistReply', id=10, kind=2, utcMs=102, bootNs=9,
                          startNs=6, endNs=8, fixNs=7))
        counts = link.summary()['exchanges']
        for key in ('orbit_pause_budget', 'orbit_pause_battery', 'gps_starts', 'positions', 'without_search'):
            self.assertEqual(counts[key], 1)
        self.assertNotIn('orbit_extensions', counts)

    def test_cache_check_is_separate_from_gps_and_clock(self):
        link = AssistLog()
        link.observe(dict(type='assistRequest', id=9, kind=1, bootNs=1))
        link.observe(dict(type='assistRequest', id=10, kind=1, check=True, bootNs=2))
        link.observe(dict(type='assistNetwork', id=10, bootNs=3, cached=False))
        link.observe(dict(type='assistHistory', bootNs=4, id=10, utcMs=500000, fixNs=1))
        link.observe(dict(type='assistReply', id=10, kind=1, utcMs=600000, bootNs=5))
        counts = link.summary()['exchanges']
        for k in ('clock_requests', 'cache_checks', 'check_network_reports', 'check_gps_reports'):
            self.assertEqual(counts[k], 1)
        self.assertNotIn('gps_starts', counts)
        old = slot(500, 19, flags=64|3|8|16, receiver_tod_ms=10, age_ms=100100)
        clock = slot(600, 19, flags=65, receiver_tod_ms=10, age_ms=100, candidates=2)
        got = link.deliveries(slots(old + clock))
        self.assertEqual((got['checks_delivered'], got['check_gps_forwarded']), (1, 1))
        self.assertTrue(link.shared(dict(elapsedNs=1)))

    def test_history_is_separate_from_search_and_reference(self):
        link = AssistLog()
        link.observe(dict(type='assistHistory', bootNs=9, id=1, utcMs=100123, fixNs=7))
        link.observe(dict(type='assistReply', bootNs=10, id=1, kind=2, utcMs=700123, writes=2, skipped=0))
        old = slot(100, 19, flags=3|8|16, receiver_tod_ms=1, measured_chain_or_unused_m=123, age_ms=600000)
        clock = slot(700, 19, flags=2|32, receiver_tod_ms=1, measured_chain_or_unused_m=123, age_ms=50)
        counts = link.deliveries(slots(old + clock))
        self.assertEqual((counts['delivered'], counts['positions_forwarded']), (1, 0))
        self.assertEqual((counts['history_delivered'], counts['history_forwarded']), (1, 1))
        self.assertTrue(link.shared(dict(elapsedNs=7)))
        self.assertEqual(link.counts['gps_starts'], 0)

    def test_retries_keep_original_time_out_of_forecast_targets(self):
        link = AssistLog()
        for fix in [True, False]:
            link.observe(dict(type='assistRetry', bootNs=700000000000, id=1, utcMs=100123,
                              position=fix, sampleMs=5000+int(fix)))
        link.observe(dict(type='assistReply', bootNs=700000000001, id=1, utcMs=800000,
                          kind=2, extendedSearch=True))
        self.assertTrue(link.shared(dict(elapsedNs=5000999999)))
        self.assertTrue(link.shared(dict(elapsedNs=5001000002)))
        self.assertFalse(link.shared(dict(elapsedNs=5002000000)))
        self.assertIn((1, 100123), link.history)
        for k in ('retried_positions', 'retried_epochs', 'extended_searches'):
            self.assertEqual(link.counts[k], 1)

    def test_signal_delivery_and_early_position_are_one_exchange(self):
        link = AssistLog()
        link.observe(dict(type='assistRequest', kind=2, seed=True, bootNs=0))
        link.observe(dict(type='assistEarly', id=12, utcMs=5000100, fixNs=8000000, bootNs=1))
        link.observe(dict(type='assistCollect', id=12, bootNs=2))
        link.observe(dict(type='assistReply', id=12, kind=2, utcMs=5059000, bootNs=3,
                          writes=310, skipped=2))
        early = slot(5000, 19, flags=128|64|26, receiver_tod_ms=12, age_ms=200)
        final = slot(5059, 19, flags=32|64|2, receiver_tod_ms=12, age_ms=100,
                     measured_dmps=14, scheduled_dmps=3, predicted_dmps=12,
                     course_deg=7, delay_s=6, spread_m=4, run=2, station=5000)
        got = link.deliveries(slots(early + final))
        self.assertEqual((got['positions_forwarded'], got['delivered'], got['signal_windows']), (1, 1, 1))
        self.assertEqual((got['matched_epochs'], got['applied_epochs'], got['shadow_updates']), (7, 6, 2))
        self.assertEqual((link.counts['orbit_requests'], link.counts['signal_frames']), (1, 310))
        self.assertIn(8000000, link.sent)

    def test_separate_epochs(self):
        # The badge misses the next minute after its second fix. An
        # overlapping synthetic mask must leave the real gap available.
        data = self.ride((10, 1, {}), (13, 2, {'ms': 13800}), (13, 1, {}),
                         (25, 2, {}), (43, 2, {}), (73, 2, {}))
        fixes = self.fixes(10000, 13000, 40000, 43000, 73000)
        buf = StringIO()
        rows = commands(data, fixes, [], buf, (30, 60))
        result = summarize(rows)
        self.assertEqual(result['gap'][30]['unavailable'], 1)
        self.assertEqual(result['masked'][30]['unavailable'], 1)
        self.assertEqual(result['phone'][30]['unavailable'], 2)
        self.assertEqual(summarize(rows, 13000, 73000).keys(), {'gap'})
        commands_by_origin = buf.getvalue().split('B 2\n')[1].split('C\n')[0].splitlines()
        self.assertEqual([x.split()[:2] for x in commands_by_origin],
                         [['R', '3'], ['Y', '30000'], ['R', '4'], ['Y', '60000']])
        # Moving a future label must leave all prefix commands unchanged.
        fixes[40000]['lon'] += 1
        other = StringIO()
        commands(data, fixes, [], other, (30, 60))
        before = buf.getvalue().rsplit('C\n', 1)[1]
        after = other.getvalue().rsplit('C\n', 1)[1]
        self.assertNotEqual(before, after)
        self.assertEqual(before.split('Y ')[0], after.split('Y ')[0])
        self.assertIn('P 0 ', before.split('Y ')[0])
        self.assertNotIn('P 2 ', before.split('Y ')[0])

    def test_single_fix_uses_identical_origins_and_targets(self):
        data = self.ride((10, 1, {}), (13, 2, {}), (25, 2, {}), (73, 2, {}))
        fixes = self.fixes(10000, 13000, 40000, 43000, 70000, 73000)
        buf = StringIO()
        rows = commands(data, fixes, [], buf, (30, 60), single=True)
        def pairs(mode):
            return [(r['start'], r['end'], r['horizon']) for r in rows if r['mode'] == mode]
        self.assertTrue(pairs('single'))
        self.assertEqual(pairs('single'), pairs('phone'))
        chunks = [c for c in buf.getvalue().split('C\n') if c.startswith('P ')]
        self.assertGreater(chunks[0].count('P '), 1)
        self.assertTrue(all(c.count('P ') == 1 for c in chunks[1:]))
        self.assertEqual(''.join(chunks[1:]), chunks[0])

    def test_paired_blocks(self):
        def case(start, score):
            return dict(mode='phone', horizon=30, start=start, end=start+30000, reports=0, anchor_age_ms=0,
                        trials={'default': [10, 2, 15], 'alternative': [score, 3, 10]})
        pairs = [case(1000, 9), case(31000, 13), case(601000, 6)]
        stat = summarize(pairs)['phone'][30]['trials']['alternative']
        self.assertEqual((stat['blocks'], stat['improved_blocks']), (2, 1))
        self.assertEqual(stat['energy_m'], 28/3)

    def test_breaks_and_clock(self):
        a, b = (10, 1, {}), (40, 1, {})
        fixes = self.fixes(10000, 40000)
        self.assertEqual(commands(self.ride(a, b), fixes, [(20000, 21000)], StringIO()), [])
        for mid in [bytes(ROW.size), self.ride((20, 4, {})), slot(20, 2),
                    self.ride((20, 2, {'ms': 30000})), self.ride((20, 13, {}))]:
            self.assertEqual(commands(self.ride(a) + mid + self.ride(b), fixes, [], StringIO()), [])
        data = self.ride((10, 1, {'ms': 2**32-10000}), (40, 1, {'ms': 20000}))
        pairs = commands(data, fixes, [], StringIO())
        self.assertEqual([p['badge_fixes'] for p in pairs], [0, 0])


class Sidecar(unittest.TestCase):
    @unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'requires JDK 11 or later')
    def test_motion_coverage(self):
        app = Path(__file__).resolve().parents[1] / 'android/rail-sidecar'
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(['javac', '--release', '11', '-d', tmp,
                            app / 'src/org/railbadge/sidecar/MotionCoverage.java',
                            app / 'test/MotionCoverageProbe.java'], check=True)
            subprocess.run(['java', '-ea', '-cp', tmp, 'org.railbadge.sidecar.MotionCoverageProbe'], check=True)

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
            requests = range(20, seconds + 1, 600)
            if requests:
                stats = report['acquisition']['exchanges']
                for field in ('position_requests', 'historical_positions', 'positions', 'acknowledged'):
                    self.assertEqual(stats[field], len(requests))
                shared = {f['elapsedNs'] for f in fixes.values() if f.get('shared')}
                expected = {s * 10**9 for t in requests for s in (t, t - (10 if t < 330 else 330))}
                self.assertEqual(shared, expected)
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

    def test_unsolved_clock_differences(self):
        # Both reception times share one clock. The SV transmit times straddle Sunday.
        a = dict(SIGNAL, code='C', txNs=WEEK_NS-8000000, offsetNs=-400.75)
        b = dict(SIGNAL, code='C', sv=2, txNs=1000000, offsetNs=-420.25, state=16399)
        r = dict(RAW, signals=[b, a, dict(a, txSigmaNs=25, txNs=10)],
                 wallMs=UTC+2300, clock=dict(timeNs=56789, discontinuities=1, leapS=18))
        self.assertFalse(gps_l1(r))
        label, week, signals = relative_l1(r)
        self.assertEqual((label, week), (UTC+57, 2399))
        self.assertEqual([m['sv'] for m in signals], [1, 2])
        self.assertEqual(signals[0]['relative_m'], 0)
        self.assertAlmostEqual(signals[1]['relative_m'], (-9000000-19.5)*.299792458)
        self.assertNotIn('pseudorange_m', signals[0])
        origin = dict(r, clock=dict(r['clock'], timeNs=999999999999), wallMs=UTC-900)
        self.assertEqual(relative_l1(origin), (label, week, signals))
        for change in (dict(state=17), dict(state=16399 | 16), dict(system=3), dict(sv=1),
                       dict(code='X'), dict(txNs=99000000), dict(offsetNs=float('nan'))):
            self.assertFalse(relative_l1(dict(r, signals=[a, dict(b, **change)]))[2])
        self.assertFalse(relative_l1(dict(r, wallMs=UTC+9000))[2])
        self.assertFalse(relative_l1(dict(r, clock=CLOCK))[2])
        self.assertFalse(relative_l1(dict(r, clock={}))[2])
        self.assertTrue(relative_l1(dict(r, clock={}), 18)[2])
        report, _, _, pairs = read_session(BytesIO(block(START, r, r, STOP)))
        self.assertEqual(report['gps_l1_difference_only_epochs'], 1)
        self.assertFalse(report['gps_l1_pair_epochs'] or pairs)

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
