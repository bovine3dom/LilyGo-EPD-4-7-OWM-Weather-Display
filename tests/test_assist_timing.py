# SPDX-License-Identifier: GPL-3.0-only
import gzip
from contextlib import redirect_stdout
from io import BytesIO, StringIO
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
import zlib
from assist_timing import ARMS, ARM_NAMES, MotionInputs, compare, diagnose, observations, recorded_replies, scenarios, summarize
from course_proxy import CourseProxy


def trace(*rows):
    return BytesIO(gzip.compress(b''.join(json.dumps(r).encode()+b'\n' for r in rows)))


def scores(call, offset, missing=None, partial=None):
    for i, _ in enumerate(ARMS):
        status = 'missing' if i == missing else f'{int(i == partial)} {call*10+i} 0.79'
        yield f'Score 0 {call} {i} 0 1700000001000 {offset} 1 0 140000 {status}'


class Timing(unittest.TestCase):
    def test_request_offsets_are_in_seconds(self):
        with tempfile.TemporaryDirectory() as work:
            phone = Path(work)/'trace.gz'
            phone.write_bytes(trace(dict(type='fix', utcMs=1000, elapsedNs=12345678, bootNs=14345679,
                                         wallMs=3000, lat=45, lon=9, accuracyM=700)).getvalue())
            for option, kind, value in [('--pinned-offset', 'P', 0), ('--pinned-offset', 'P', 540),
                                        ('--automatic', 'A', 420)]:
                output = subprocess.check_output(
                    [sys.executable, Path(__file__).with_name('assist_timing.py'), 'extract', phone,
                     '--leg', '1970-01-01T00:00:00Z', '1970-01-01T01:00:00Z', 'IC',
                     option, str(value)], text=True)
                header, service, fix = output.splitlines()
                self.assertEqual(header, f'{kind} 5000 {value} 1')
                self.assertEqual('IC' in service, kind == 'P')
                self.assertTrue(fix.startswith('P 1000 '))

    def test_delivery_epoch_and_uncertainty(self):
        row = dict(type='fix', utcMs=1000, elapsedNs=12345678, bootNs=14345679, wallMs=3000,
                   lat=45, lon=9, accuracyM=700)
        self.assertEqual(list(observations(trace(row, row, dict(row, utcMs=1200, mock=True)))),
                         [(1000, 1003, 450000000, 90000000, 700, -1, -1)])
        speed = dict(row, speedMps=35, speedSigmaMps=8.03, bearingSigmaDeg=61)
        course = dict(row, utcMs=1100, bearingDeg=17, bearingSigmaDeg=61)
        self.assertEqual([x[-2:] for x in observations(trace(speed, course), quality=True)],
                         [(8.03, -1), (-1, 61)])
        with self.assertRaises(ValueError):
            list(observations(trace(dict(type='start', requestsOnly=True))))

    def test_interrupted_phone_replay_keeps_only_verified_checkpoints(self):
        row = dict(type='fix', utcMs=1000, elapsedNs=12345678, bootNs=14345679,
                   lat=45, lon=9, accuracyM=300)
        good = trace(row).getvalue()
        last = trace(dict(row, utcMs=3000)).getvalue()
        with self.assertWarnsRegex(RuntimeWarning, '1 verified'):
            inputs = list(observations(BytesIO(good + last[:-2])))
        self.assertEqual(inputs, list(observations(BytesIO(good))))
        with self.assertRaisesRegex(ValueError, 'first complete'):
            list(observations(BytesIO(last[:-4])))
        corrupt = bytearray(last)
        corrupt[-8] ^= 1
        with self.assertRaises(zlib.error):
            list(observations(BytesIO(good + corrupt)))

    def test_independent_course_pairs_and_delayed_delivery(self):
        proxy = CourseProxy()
        for stamp, bearing in ((0, 170), (1000, 355), (1500, 150), (4000, 5), (5000, 100),
                               (6000, 10), (9000, 355), (11000, 20), (15000, 90)):
            proxy.observe(dict(type='fix', utcMs=stamp, bootNs=stamp*1000000+1000001, elapsedNs=stamp*1000000,
                               bearingDeg=bearing, bearingSigmaDeg=3 if stamp % 5000 == 1000 else 4))
        self.assertFalse(any(proxy.reserved(t) for t in (0, 999, 15000, 15999)))
        self.assertFalse(proxy.reserved(2000))
        self.assertEqual(list(proxy.turns([(0, 9002)])), [(1000, 4000, 4002, 10, 0, 0, 0, 5)])
        self.assertEqual(list(proxy.turns([(0, 2500), (2500, 18000)])), [(6000, 9000, 9002, -15, 0, 0, 0, 5)])
        proxy.noise = [dict(right_deg=44, transverse_deg=9, gyro_max_gap_s=.05, gravity_max_gap_s=.1)]
        self.assertEqual(next(proxy.turns([(0, 6000)]))[3:], (54, 9, -1, .1, 5))

    def test_synthetic_yaw_repeats_without_using_reserved_position_checks(self):
        def synth(seed, change):
            proxy = CourseProxy(seed=seed)
            for t, angle in [(0, change), (1000, 355), (4000, 5), (6000, 5), (9000, 10)]:
                proxy.observe(dict(type='fix', utcMs=t, bearingDeg=angle, bearingSigmaDeg=2,
                                   bootNs=t*1000000, elapsedNs=t*1000000))
            return list(proxy.turns([(0, 10000)]))
        a = synth(1, 0)
        self.assertEqual(a, synth(1, 110))
        self.assertEqual(len(a), 2)
        self.assertNotEqual(a[0][3], synth(2, 0)[0][3])
        self.assertEqual(a[0][:3], (1000, 4000, 4000))
        self.assertEqual(synth(None, 0)[0][3], 10)

    def test_motion_uses_measurement_clock_and_waits_for_last_callback(self):
        anchor = dict(type='fix', utcMs=1000, elapsedNs=0, bootNs=0, lat=45, lon=9, accuracyM=10)
        rows = [dict(anchor, utcMs=15000), anchor, dict(type='motionStart', id=-1)]
        for t in (0, 1_000_000_000):
            for k, z in [('gravity', 9.81), ('gyro', -1)]:
                rows.append(dict(type='motion', id=-1, sensor=k, elapsedNs=t, bootNs=t+1000001,
                                 wallMs=7000, x=0, y=0, z=z))
        sensors = MotionInputs()
        list(observations(trace(*rows), sensors))
        self.assertEqual(list(sensors.turns([(0, 2002)])), [])
        self.assertEqual(list(sensors.turns([(1001, 3000)])), [])
        self.assertEqual(list(sensors.turns([(0, 3000)])), [(1000, 2000, 2002, 57.2958, 0, -1, 1.)])
        with self.assertRaises(ValueError):
            list(MotionInputs().turns([(0, 3000)]))

    def test_joint_motion_aligns_blocks_and_retains_partial_turns(self):
        data = MotionInputs(joint=True)
        data.observe(dict(type='fix', elapsedNs=0, utcMs=1000))
        data.observe(dict(type='motionStart', id=-1))
        for i in range(151):
            t = i*25_000_000
            for sensor, z in [('accel', 9.81), ('gravity', 9.81), ('gyro', -.1)]:
                if i < 120 or sensor != 'accel':
                    data.observe(dict(type='motion', sensor=sensor, id=-1, elapsedNs=t,
                                      bootNs=4_000_000_001 if i == 119 and sensor == 'accel' else t,
                                      wallMs=t//10**6, x=0, y=0, z=z))
        first, second = data.turns([(0, 6000)])
        self.assertEqual(first[:3], (1000, 4000, 5001))
        self.assertEqual(first[-1], -1)
        self.assertEqual(second[:3], (4000, 4750, 5001))
        self.assertGreater(second[3], 0)
        self.assertEqual((second[-1], data.scored), (0, 1))

    def test_clock_sources_and_incomplete_searches(self):
        data = MotionInputs()
        reply = dict(type='assistReply', kind=2, id=1, bootNs=9_000_000_000, utcMs=13000,
                     startNs=3_000_000_000, endNs=8_000_000_000)
        data.observe(reply)
        data.observe(dict(reply, kind=1, id=2, utcMs=10000))
        data.observe(dict(reply, id=3, startNs=0))
        data.observe(dict(reply, id=3, startNs=0, utcMs=10100))
        self.assertEqual(data.searches, [(3_000_000_000, 8_000_000_000, 9_000_000_000)])
        self.assertEqual(data.receipt_offsets(), {1: 0, 2: 3000})  # no GPS anchor
        gps = MotionInputs()
        gps.observe(reply)
        gps.observe(dict(type='fix', utcMs=10000, elapsedNs=9_000_000_000))
        self.assertEqual(gps.receipt_offsets(), {1: -3000})

    def test_search_motion_waits_for_callback_and_reply(self):
        sensors = MotionInputs()
        sensors.observe(dict(type='assistReply', kind=2, id=1, bootNs=11_000_000_000, utcMs=11000,
                             startNs=2_000_000_000, endNs=10_000_000_000))
        sensors.receipt_offsets()
        def segment(a, b, delay=0):
            return dict(start_ns=a*10**9, end_ns=b*10**9, ready_ns=b*10**9+delay,
                        right_deg=0, transverse_deg=1, gyro_max_gap_s=.04, gravity_max_gap_s=.06,
                        accel_max_gap_s=.08, horizontal_mps2=.2, vibration_mps2=.1)
        sensors.log.motion = [dict(segments=[segment(1, 4), segment(4, 7), segment(7, 10, 1)])]
        def samples(until):
            return list(sensors.turns([(0, until)], dynamics=True, searches_only=True))
        self.assertEqual(samples(11000), [])
        self.assertEqual(samples(11001), [(4000, 7000, 11000, 0, 1, -1, .08, .1, .2)])

    def test_turn_trial_matches_identical_fixes(self):
        rows = [f'Turn 0 0 {i} 0 12345 0 1 4 8000 0 42 0.6' for i in range(4)]
        output = StringIO()
        with redirect_stdout(output):
            summarize([*rows, 'Turns 2 17 2 1 0 0'])
        self.assertIn("whole turns {'applied': 17, 'no_path': 2, 'grid_change': 1", output.getvalue())
        self.assertIn('mirrored', output.getvalue())
        with self.assertRaises(ValueError):
            summarize(rows+[rows[0].replace('Turn', 'Course')])
        self.assertIn('phone complete <10s targets 1', output.getvalue())
        for changed in ('4 18000', '5 8000'):
            with self.assertRaises(ValueError):
                summarize(rows[:-1] + [rows[-1].replace('4 8000', changed)])

    def test_vector_trial_requires_the_same_epochs_and_receiver(self):
        rows = [f'BadgeVector 0 0 {i} 0 12345 0 1 4 8000 0 42 0.6' for i in range(len(ARM_NAMES['BadgeVector']))]
        output = StringIO()
        with redirect_stdout(output):
            summarize(rows)
        self.assertIn('opposite', output.getvalue())
        with self.assertRaisesRegex(ValueError, 'Neutral turn'):
            summarize(rows[:-1]+[rows[-1].replace('42', '45')])
        for bad in (rows[-1].replace('8000', '9000'), rows[-1].replace('BadgeVector', 'PhoneVector')):
            with self.assertRaises(ValueError):
                summarize(rows[:-1]+[bad])

    def test_delayed_turn_controls_use_same_fixes(self):
        rows = [f'OrderCourse 0 0 {i} 0 12345 0 1 4 8000 0 42 0.6' for i in range(9)]
        output = StringIO()
        with redirect_stdout(output):
            summarize(rows)
        self.assertIn('s-batch', output.getvalue())
        self.assertIn('b-weak', output.getvalue())
        self.assertIn('neutral', output.getvalue())
        with self.assertRaises(ValueError):
            summarize(rows[:-1]+[rows[-1].replace('8000', '9000')])
        with self.assertRaisesRegex(ValueError, 'Neutral turn'):
            summarize(rows[:-1]+[rows[-1].replace('42', '45')])

    def test_overlap_and_partial(self):
        output = StringIO()
        with redirect_stdout(output):
            summarize([*scores(1, 150000), *scores(2, -30000, partial=1)])
        text = output.getvalue()
        self.assertIn('phone partial all targets 1 calls 1', text)
        self.assertIn('phone partial approach', text)
        self.assertIn('20.00', text)
        self.assertNotIn('phone complete', text)

    def test_signed_tails_use_the_selected_observation_age(self):
        rows = ['Score 0 1 3 0 80000 150000 0 0 420000 0 300 .4 1 .5 .5 .1 0 50 12',
                'Score 0 2 3 0 80000 -10000 1 1 32000 0 124 .99 2 .02 .98 .8 0 102 10',
                'Score 0 2 3 0 90000 0 1 1 42000 0 2 .50 2 .01 .5 .9 7 100 20',
                'Score 0 2 3 1 90000 0 1 1 42000 1 17 .97 2 .99 .5 .1 -1 250 100',
                'Score 0 2 3 0 100000 10000 1 1 52000 missing']
        out = StringIO()
        with redirect_stdout(out):
            diagnose([rows], 'arr-90')
        text = out.getvalue()
        self.assertIn("('phone', 'missing'): 1", text)
        self.assertIn('phone complete station/<60s 2 63.00 50.0/50.0/50.0/50.0 1 1 0 1 1 1 0', text)
        self.assertIn('badge partial station/run 1 17.00 0.0/0.0/0.0/0.0 1 0 1 0 0 0 0', text)
        self.assertNotIn('call/0.1', text)
        with self.assertRaises(ValueError):
            diagnose([rows], 'value')

    def test_budget_has_separate_receivers_and_counts(self):
        rows = [f'Budget 0 0 {i} {badge} 12345 0 0 1 800000 0 42 0.6'
                for badge in (0, 1) for i in range(3)]
        rows += ['Cost 0 1 6 4 1', 'Cost 1 1 5 4 2']
        output = StringIO()
        with redirect_stdout(output):
            summarize(rows)
        text = output.getvalue()
        self.assertIn('hold-90 requests=11 positions=8 held=3', text)
        self.assertIn('badge complete all targets 1 legs 1', text)
        self.assertIn('phone complete 600s+ targets 1 legs 1', text)
        self.assertNotIn('approach', text)

    def test_policy_separates_cache_checks_and_searches(self):
        rows = [f'Policy 0 0 {i} 0 12345 0 1 1 180000 0 42 0.6' for i in range(2)]
        rows += ['Cost 0 0 6 4 0', 'Cost 0 1 6 4 3']
        output = StringIO()
        with redirect_stdout(output):
            summarize(scenarios([rows, rows]))
        text = output.getvalue()
        self.assertIn('previous requests=12 positions=8 checks=0', text)
        self.assertIn('value requests=12 positions=8 checks=6', text)
        self.assertIn('phone complete station targets 2 legs 1', text)

    def test_noise_pairing_locks_reference_age_and_input_count(self):
        for kind in ('Local', 'GPS'):
            rows = [f'{kind} 0 0 {i} 0 12345 0 1 4 8000 0 42 0.6' for i in range(len(ARM_NAMES[kind]))]
            output = StringIO()
            with redirect_stdout(output):
                summarize(rows)
            self.assertIn('phone complete <10s targets 1', output.getvalue())
            for changed in ('4 18000', '5 8000'):
                with self.assertRaises(ValueError):
                    summarize(rows[:-1] + [rows[-1].replace('4 8000', changed)])

    def test_platform_trial_freezes_observations(self):
        rows = [f'Footprint 0 0 {i} 0 12345 0 1 1 180000 0 42 0.6' for i in range(2)]
        output = StringIO()
        with redirect_stdout(output):
            summarize(rows)
        self.assertIn('point', output.getvalue())
        self.assertIn('spread', output.getvalue())
        with self.assertRaises(ValueError):
            summarize([rows[0], rows[1].replace('180000', '80000')])

    def test_compare_matches_pairs_and_uses_original_age(self):
        before = ['Policy 0 0 1 0 12345 0 1 3 400000 0 45 .95', 'Cost 0 1 3 2 1']
        after = ['Policy 0 0 1 0 12345 0 1 3 10000 1 23 .42', 'Cost 0 1 3 2 2']
        output = StringIO()
        with redirect_stdout(output):
            summarize(compare([(before, after)]*2, 'value'), comparison='value')
        text = output.getvalue()
        self.assertIn('after requests=6 positions=4 checks=4', text)
        self.assertIn('phone partial 300-599s targets 2 legs 1', text)
        self.assertIn('45.00', text)
        self.assertIn('23.00', text)
        with self.assertRaises(ValueError):
            summarize(compare([(before, [after[0].replace('12345', '67890')])], 'value'))
        with self.assertRaises(ValueError):
            summarize(compare([(before, after)], 'as-due'))

    def test_recorded_cooldown_starts_at_delivery_and_counts_each_time_once(self):
        def event(flags, sec):
            return SimpleNamespace(kind=19, utc=sec, measured_chain_or_unused_m=123, age_ms=2000, flags=flags)

        replies = recorded_replies([event(10, 1000), event(3, 1100), event(1, 1500), event(2, 1700)])
        self.assertEqual(replies, [(1002123, True), (1702123, False)])
        rows = [f'Budget 0 0 {i} 0 {utc} 0 1 1 60000 0 20 0.4'
                for utc in (1002122, 1002123, 1602122, 1602123, 1702124) for i in range(3)]
        output = StringIO()
        with redirect_stdout(output):
            summarize(scenarios([rows, rows]), replies)
        text = output.getvalue()
        self.assertIn('Phone station times: 5', text)
        self.assertIn('position=2 other=1 outside=2', text)
        self.assertIn('phone complete all targets 10 legs 1', text)

    def test_failure_is_separate_from_a_missed_search(self):
        output = StringIO()
        with redirect_stdout(output):
            summarize(scores(1, 0, missing=1))
        self.assertIn("('phone', 'early'): 1", output.getvalue())
        self.assertNotIn('targets', output.getvalue())
        with self.assertRaises(ValueError):
            summarize(list(scores(1, 0))[:-1])


if __name__ == '__main__':
    unittest.main()
