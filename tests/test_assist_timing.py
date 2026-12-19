# SPDX-License-Identifier: GPL-3.0-only
import gzip
from contextlib import redirect_stdout
from io import BytesIO, StringIO
import json
from types import SimpleNamespace
import unittest
from assist_timing import ARMS, ARM_NAMES, MotionInputs, compare, diagnose, observations, recorded_replies, scenarios, summarize


def trace(*rows):
    return BytesIO(gzip.compress(b''.join(json.dumps(r).encode()+b'\n' for r in rows)))


def scores(call, offset, missing=None, partial=None):
    for i, _ in enumerate(ARMS):
        status = 'missing' if i == missing else f'{int(i == partial)} {call*10+i} 0.79'
        yield f'Score 0 {call} {i} 0 1700000001000 {offset} 1 0 140000 {status}'


class Timing(unittest.TestCase):
    def test_delivery_epoch_and_uncertainty(self):
        row = dict(type='fix', utcMs=1000, elapsedNs=12345678, bootNs=14345679, wallMs=3000,
                   lat=45, lon=9, accuracyM=700)
        self.assertEqual(list(observations(trace(row, row, dict(row, utcMs=1200, mock=True)))),
                         [(1000, 1003, 450000000, 90000000, 700, -1, -1)])
        with self.assertRaises(ValueError):
            list(observations(trace(dict(type='start', requestsOnly=True))))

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

    def test_turn_trial_matches_identical_fixes(self):
        rows = [f'Turn 0 0 {i} 0 12345 0 1 4 8000 0 42 0.6' for i in range(4)]
        output = StringIO()
        with redirect_stdout(output):
            summarize([*rows, 'Turns 2 17 2 1 0 0'])
        self.assertIn("whole turns {'applied': 17, 'no_path': 2, 'grid_change': 1", output.getvalue())
        self.assertIn('mirrored', output.getvalue())
        self.assertIn('phone complete <10s targets 1', output.getvalue())
        for changed in ('4 18000', '5 8000'):
            with self.assertRaises(ValueError):
                summarize(rows[:-1] + [rows[-1].replace('4 8000', changed)])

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
