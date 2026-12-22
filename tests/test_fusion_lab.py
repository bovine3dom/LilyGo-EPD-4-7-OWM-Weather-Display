# SPDX-License-Identifier: GPL-3.0-only
from collections import Counter, defaultdict
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
import zlib

from blackouts import BASE, Case, candidates, checked, compare, fit, losses, measurements, report, trial_results, winner
from fusion_lab import ROW, checked_requests, motion_rows, paired, rest_scores, targets, vector_counts
from service_attribution import choices, outcomes
from assist_timing import MotionInputs
from fusion_lab import rolling_intervals, rolling_stream
from rolling_delivery import schedule


def row(kind, utc, flags=0, ms=0):
    a = [0]*len(ROW.unpack(bytes(ROW.size)))
    a[:5] = [0x31474c52, 1, ms, utc, ms]
    a[9], a[26], a[27] = ms, kind, flags
    a[-1] = zlib.crc32(ROW.pack(*a)[:-4])
    return ROW.pack(*a)


class Recorded(unittest.TestCase):
    def test_only_poll_for_recent_motion_on_a_timed_gap(self):
        samples = [(t, t, t, .2) for t in range(3000, 159000, 3000)]
        check = SimpleNamespace(boot=1, ms=10000, age_ms=5000, kind=36, quality=0, flags=3,
                                receiver_tod_ms=9, measured_chain_or_unused_m=2000)
        timed = SimpleNamespace(ms=70000, kind=24, flags=0, line=1, age_ms=15000)
        def kinds(period=60000, extra=None):
            rows = [check, timed] + ([extra] if extra else [])
            return [r[2] for r in schedule(rows, samples, period, Counter())]
        self.assertEqual(kinds(), [3, 4])
        self.assertEqual(kinds(0), [3])
        self.assertEqual(kinds(extra=SimpleNamespace(**dict(vars(check), ms=95000))), [3, 3])
        timed.flags = 32
        self.assertEqual(kinds(), [3])
        timed.flags, timed.line = 0, -1
        self.assertEqual(kinds(), [3])
        timed.line, timed.age_ms = 1, 0
        self.assertEqual(kinds(extra=SimpleNamespace(**dict(vars(check), ms=109000))), [3, 3])
        with self.assertRaises(ValueError):
            kinds(extra=SimpleNamespace(kind=37))

    def test_forecast_schedules_only_and_late_sharing(self):
        fixes = {u: dict(lat=45, lon=9, accuracyM=3000, shared=u == 3000)
                 for u in (1000, 2000, 3000, 4000, 5000)}
        rows = [row(24, i) for i in range(1, 6)]
        rows.extend([row(24, 1), row(19, 2, 8), row(27, 4, 1), row(26, 5, 2)])
        counts = Counter()
        out = list(targets(b''.join(rows), fixes, [(0, 6000)], counts))
        self.assertEqual(len(out), 1)
        self.assertEqual(out[0][:3], (0, 0, 1000))
        self.assertGreater(out[0][-1], 1900)
        self.assertEqual((counts['exposed'], counts['repeat']), (4, 1))
        with self.assertRaises(ValueError):
            list(targets(rows[0]+bytes(80), fixes, [], Counter()))

    def test_conditional_and_empty_forecast(self):
        diary = list(choices(iter(['P 5000 0 1', '1000 5000 1 11 123'])))
        rows = ['Roster 0 1000 0 0 0', 'Recorded all 0 1000 -1 missing',
                'Proposal 0 1 2 67108875 123', 'Pool 0 1 0 1 0',
                'Roster 0 2000 1 2 2', 'Recorded all 0 2000 500 1 5 .4',
                'Roster 0 3000 1 2 2', 'Component 0 3000 25 123 .07 87 .8',
                'Recorded all 0 3000 1500 1 7 .1']
        out = list(outcomes(rows, diary, [(0, 25, 123)]))
        self.assertEqual([x[1] for x in out], ['before-search', 'ranked-no-law', 'below-10%'])
        self.assertEqual(out[-1][3:], ((7., .1), (.07, 87., .8)))
        with self.assertRaisesRegex(ValueError, 'mass'):
            list(outcomes(rows[:-1]+['Component 0 3000 15 123 1 87 .8', rows[-1]], diary))

    def test_motion_delivery(self):
        def event(kind, utc, flags=0):
            return SimpleNamespace(kind=kind, utc=utc, ms=utc*1000-1000, receiver_tod_ms=0, flags=flags, boot=1)
        records = [event(24, 2), event(24, 4), event(24, 6), event(4, 7, 32),
                   event(24, 9), event(13, 10), event(24, 11)]
        turns = [(2100, 3200, 4100, 60., 2., -1., .04), (6800, 8000, 8800, 9., 7., .5, .04),
                 (9500, 10500, 10900, -30., 0., -1., .05), (11500, 12500, 12700, 0., 0., -1., .04)]
        counts = Counter()
        self.assertEqual(list(motion_rows(records, turns, counts)), [(2, 3100, 1100, 2200, 60., 2., -1., .04)])
        self.assertEqual(counts, dict(delivered=1, across_boundary=2, after_clock=1, clock_spans=3))
        with self.assertRaisesRegex(ValueError, 'delivery'):
            list(motion_rows(records, turns[1:2]+turns[:1], Counter()))

    def test_phone_elapsed_clock_preserves_search_at_a_clock_switch(self):
        def event(kind, ms, utc, key=0, flags=0):
            return SimpleNamespace(kind=kind, ms=ms, utc=utc, receiver_tod_ms=key, flags=flags,
                                   age_ms=0, boot=1, measured_chain_or_unused_m=0)
        rows = [event(19, 1000, 2, 1), event(24, 2000, 3), event(19, 3000, 7, 2),
                event(24, 5000, 9), event(19, 6000, 17, 3, 3), event(19, 6100, 19, 4, 128),
                event(19, 6980, 11, 5), event(24, 8000, 12)]
        turns = [(3100, 5100, 5600, 2.), (5100, 8100, 8700, 4.)]
        counts = Counter()
        out = list(motion_rows(rows, turns, counts, True, {2: -3000, 5: -3000}))
        self.assertEqual(counts, dict(clock_spans=1, delivered=2, after_clock=0))
        self.assertEqual(out, [(3, 4600, 2100, 4100, 2.), (7, 7680, 4100, 7080, 4.)])
        self.assertEqual(list(motion_rows(rows, turns, Counter(), True)), [])

    def test_rolling_callback_grid_and_earliest_contact(self):
        def monitor(start, ready):
            return dict(type='rolling', startNs=start, readyNs=ready,
                        vibration=.05, bounce=.009, swing=.02)
        s = 10**9
        rows = [monitor(0, 3*s+1), monitor(3*s, 7*s)]
        inputs = MotionInputs()
        series = rolling_stream(rows, inputs, [], {})
        def deliver(batch=0, contacts=None):
            return list(rolling_intervals(series, s, [(1000, 8500)], batch, contacts))
        self.assertEqual([x[:3] for x in deliver()], [(1000, 4000, 4001), (4000, 7000, 8000)])
        self.assertTrue(all(-1 < x[-1] < 0 for x in deliver()))
        self.assertEqual([x[2] for x in deliver(6000)], [7000, 13000])
        self.assertEqual([x[2] for x in deliver(6000, [5*s, 7*s])], [9000])
        self.assertFalse(deliver(6000, []))
        for bad in ([rows[0]]*2, [monitor(s, 3*s)], [monitor(0, 9*s), rows[1]]):
            with self.assertRaisesRegex(ValueError, 'rolling'):
                rolling_stream(bad, inputs, [], {})

    def test_rolling_delivery_uses_callback_and_trailing_state_only(self):
        from imu_events import Block, STEP, S
        series = [Block(i*STEP, (i+1)*STEP, .01, .001 if i < 7 else .1, 0) for i in range(14)]

        def plan(**kwargs):
            return [x[:3] for x in rolling_intervals(series, 0, [(0, 43000)], 12000, **kwargs)]

        # The fifth moving block ends at 36 s. The first seven quiet
        # blocks only initialise the phone. No later block can travel back.
        alert = plan(on_change=True)
        self.assertEqual(len(alert), 12)
        self.assertEqual({t for a, b, t in alert}, {39000})
        self.assertEqual(plan(on_change=True, backlog_s=9), [(30000, 33000, 39000), (33000, 36000, 39000)])
        both = plan(timer_s=15, on_change=True)
        self.assertEqual([a for a, b, t in both], list(range(0, 42000, 3000)))
        self.assertEqual([t for a, b, t in both], [18000]*4+[33000]*4+[39000]*4+[63000]*2)
        for bad in (dict(timer_s=-1), dict(backlog_s=5), dict(on_change=True, contacts=[60*S])):
            with self.assertRaisesRegex(ValueError, 'schedule'):
                plan(**bad)

    def test_rolling_pairs_and_neutral(self):
        rows = [f'Recorded {arm} 0 4000 3000 0 10 .8' for arm in
                ('all', 'rolling', 'inverse', 'rolling+turns', 'rolling+reverse-turns', 'motion-neutral')]
        groups, _ = paired(rows)
        self.assertEqual(len(groups['rolling+turns', 'complete', 'all']), 1)
        with self.assertRaisesRegex(ValueError, 'Neutral'):
            paired(rows[:-1]+[rows[-1].replace('10 .8', '10 .9')])

    def test_hold_labels_only_partition_scored_times(self):
        data = [f'Recorded {arm} 0 {t} 15000 {int(t == 71000)} 20 .7'
                for arm in ('all', 'rolling+turns') for t in (9000, 10000, 70000, 71000, 80000, 85000, 215000)]
        full, _ = paired(data)
        split, _ = paired(data, holds=[(70000, 80000), (85000, 95000)])
        for k, v in full.items():
            self.assertEqual(split[k], v)
        def count(label, scope='complete'):
            return len(split['rolling+turns', scope, label])
        self.assertEqual([count(k) for k in ('elsewhere', 'approach', 'hold', 'restart')], [2, 1, 2, 1])
        self.assertEqual(count('hold-2'), 1)
        self.assertEqual(count('hold-10-59s', 'partial'), 1)

    def test_activity_schedule_and_budget(self):
        trials = ['in-search', 'one-burst', 'continuous-imu', 'arrival-order', 'probe-only']
        rows = [f'Activity {name} 2 3 {int(name == "one-burst")} 4 2 1 0 1 1750000' for name in trials]
        rows.append('Activity burst-control 2 3 1 4 0 0 0 0 1750000')
        counts = defaultdict(Counter)
        self.assertEqual(list(checked_requests(rows, {}, counts)), rows)
        self.assertEqual(counts['one-burst']['probes'], 1)
        for bad in (rows[:-1], rows+rows, rows[:-1]+[rows[-1].replace('3 1', '3 4')],
                    [rows[0].replace('4 2', '5 3')]+rows[1:]):
            with self.assertRaisesRegex(ValueError, 'activity'):
                list(checked_requests(bad, {}))

    def test_search_clock(self):
        rows = ['Start 0 1 1000', 'Start 0 1 616000', 'Cost 0 1 2 0 1 1']
        costs = defaultdict(Counter)
        self.assertEqual(list(checked_requests(rows, costs)), rows)
        self.assertEqual(costs[1], {'searches': 2, 'fixes': 0, 'checks': 1, 'holds': 1})
        with self.assertRaisesRegex(ValueError, 'cooldown'):
            list(checked_requests([rows[0], 'Start 0 1 615999'], costs))
        with self.assertRaisesRegex(ValueError, 'counts'):
            list(checked_requests(rows[1:], costs))
        with self.assertRaisesRegex(ValueError, 'counts'):
            list(checked_requests(rows[:1], costs))

    def test_shifted_requests_keep_the_same_target(self):
        data = ['Recorded all 2 3000 1000 0 42 .6', 'Recorded junction 2 3000 62000 0 43 .5',
                'Recorded all 2 4000 2000 0 44 .7', 'Recorded junction 2 4000 400 0 45 .5']
        groups, _ = paired(data)
        def count(key):
            return len(groups['junction', 'complete', key])
        self.assertEqual((count('<10s'), count('both-<10s')), (2, 1))
        self.assertEqual((count('trial-newer'), count('control-newer')), (1, 1))

    def test_pairwise_comparisons_survive_missing_arm(self):
        data = ['Recorded all 2 3000 1000 0 42 .6', 'Recorded no-badge 2 3000 -1 missing',
                'Recorded no-phone 2 3000 -1 1 43 .5']
        groups, missing = paired(data)
        self.assertEqual(len(groups['all', 'complete', 'all']), 1)
        self.assertEqual(len(groups['no-phone', 'partial', '<10s']), 1)
        self.assertEqual(missing['no-badge'], 1)
        reverse, _ = paired(data, 'no-phone')
        self.assertEqual(reverse['all', 'partial', 'unanchored'], [((43., .5), (42., .6))])
        with self.assertRaisesRegex(ValueError, 'baseline'):
            paired(data, 'tracks')
        with self.assertRaises(ValueError):
            paired(data + data)
        with self.assertRaisesRegex(ValueError, 'Neutral control'):
            paired(data + ['Recorded neutral 2 3000 1000 0 45 .6'])

    def test_platform_trials(self):
        names = ('all', 'prior-boarding', 'bearing', 'prior-boarding+reverse-bearing')
        rows = [f'Recorded {arm} 3 15000 7000 1 43 .5' for arm in names]
        samples = [f'Received {arm} 3 8050 8000' for arm in names]
        groups, missing = paired(rows + samples)
        self.assertFalse(missing)
        for arm in names:
            self.assertEqual(groups[arm, 'partial', '<10s'], [((43., .5), (43., .5))])
        with self.assertRaisesRegex(ValueError, 'phone samples'):
            paired(rows + samples[:-1])

    def test_discovery_uses_the_same_inputs(self):
        rows = ['Recorded all 2 3000 1000 0 42 .6', 'Recorded combined 2 3000 1000 1 32 .4']
        states = ['State all 810 3000 0 0', 'State combined 810 3000 0 0']
        groups, _ = paired(rows + states)
        self.assertEqual(groups['combined', 'partial', 'automatic'], [((42., .6), (32., .4))])
        with self.assertRaisesRegex(ValueError, 'rider choices'):
            paired(rows + [states[0], 'State combined 810 3000 1 0'])
        with self.assertRaisesRegex(ValueError, 'phone samples'):
            paired(rows + ['Received all 2 100 2000', 'Received combined 2 100 1500'])

    def test_vector_intervals_preserve_measurement_order_and_boundaries(self):
        def fix(utc, phone=False, speed=210, course=38):
            return SimpleNamespace(utc=utc, boot=1, flags=64 if phone else 0, kind=1,
                                   measured_dmps=speed, course_deg=course, receiver_tod_ms=0)
        data = [fix(4), fix(2), fix(4), fix(3, True), fix(5, speed=0), fix(6, course=-1),
                fix(8, True), None, fix(9), fix(10), fix(21), fix(80)]
        counts = vector_counts(data, [(0, 10000), (10000, 81000)])
        self.assertEqual(counts['badge'], dict(fixes=8, vectors=6, up_to_5s=1, **{'5_to_15s': 1, 'over_15s': 1}))
        self.assertEqual(counts['phone'], dict(fixes=2, vectors=2, up_to_5s=1))

    def test_stationary_comparisons_keep_all_arms_together(self):
        rows = [f'Rest 0 {i} 80000 60 .1 .1 {int(i == 2)} 7 .3' for i in range(4)]
        groups, counts = rest_scores(rows)
        self.assertEqual(groups['automatic', 'partial', '60s', 'field'], [(7., .3)])
        self.assertFalse(counts)
        with self.assertRaises(ValueError):
            rest_scores(rows[:-1])
        stand = [r.replace('Rest', 'Stand') for r in rows] + ['Stand 0 4 80000 60 .1 .1 0 6 .4']
        groups, _ = rest_scores(stand)
        self.assertEqual(groups['automatic', 'partial', '60s', 'leave'], [(7., .3)])
        self.assertEqual(groups['automatic', 'partial', '60s', 'empirical'], [(6., .4)])
        legacy, _ = rest_scores(stand[:-1])
        self.assertEqual(legacy['automatic', 'partial', '60s', 'leave'], [(7., .3)])
        with self.assertRaisesRegex(ValueError, 'Missing rest'):
            rest_scores(stand+[r.replace('80000', '90000') for r in stand[:-1]])
        with self.assertRaisesRegex(ValueError, 'control'):
            rest_scores(stand[:3]+[stand[3].replace('7 .3', '8 .3'), stand[4]])
        with self.assertRaisesRegex(ValueError, 'Mixed'):
            rest_scores(stand+rows)


class Blackouts(unittest.TestCase):
    def test_plan_and_guard(self):
        settings = list(candidates(19, 867))
        self.assertEqual(settings[0], BASE)
        self.assertEqual(len(settings), 34)
        self.assertEqual(settings, list(candidates(19, 867)))
        self.assertTrue(all(x[3] <= x[4] for x in settings))
        self.assertEqual(winner({0: (1, .1), 1: (.5, .15), 2: (.9, .09)}), 2)

    def test_fair_coverage_and_no_future_inputs(self):
        data = [f'Gap 1 {i} 1000 30 0 31000 31000 cruise {status}' for i, status in
                enumerate(['0 30 .5', '0 20 .5', '1 10 .5', 'missing'])]
        samples, totals = measurements(data, 4)
        self.assertEqual(totals['missing_3'], 1)
        self.assertEqual(set(losses(samples, 4)), {0, 1})
        self.assertEqual(winner(losses(samples, 4)), 1)
        self.assertEqual(len(compare(samples, 2)[0]['phone', 'partial', '30s']), 1)
        for bad in (data[:-1], data+data, [s.replace('31000 cruise', '1 cruise') for s in data]):
            with self.assertRaises(ValueError):
                measurements(bad, 4)

    def test_turns_arrive_before_the_check_and_neutral_is_inert(self):
        rows = ['Trial 30 K field turn neutral', 'Window 0 120000']
        rows += [f'Motion 0 {i} 30000 30 {int(i>0)} 0 {58000 if i else 0}' for i in range(3)]
        rows += [f'Gap 0 {i} 30000 30 0 60000 31000 still {int(i==1)} 12 .35' for i in range(3)]
        rows += ['Origins 0 1 0 0 1', 'Finished 1']
        names, groups, totals = trial_results(rows)
        self.assertEqual(len(groups['phone', 'partial', 'with-turns']), 1)
        self.assertEqual((names[1], totals['used']), ('turn', 1))
        joint = [s.replace('30 K field turn', '30 R field joint') for s in rows]
        self.assertEqual(trial_results(joint)[1], groups)
        with self.assertRaisesRegex(ValueError, 'Inconsistent motion'):
            trial_results(joint[:4]+[joint[4].replace('58000', '57000')]+joint[5:])
        mixed = rows.copy()
        mixed[0] = mixed[0].replace('neutral', 'mix-neutral')
        self.assertEqual(trial_results(mixed)[1], groups)
        mixed[7] = mixed[7].replace('.35', '.40')
        with self.assertRaisesRegex(ValueError, 'Neutral control'):
            trial_results(mixed)
        for index, before, after in [(4, '58000', '60001'), (3, '58000', '30000'), (4, '58000', '57000'),
                                     (7, '.35', '.26'), (9, '1', '2')]:
            bad = rows.copy()
            bad[index] = bad[index].replace(before, after)
            with self.assertRaises(ValueError):
                trial_results(bad)

    def test_freeze_whole_journey_and_reject_mixed_plans(self):
        with tempfile.TemporaryDirectory() as d, redirect_stdout(StringIO()):
            plan, results, selection = (Path(d)/x for x in ('plan', 'gaps', 'selection'))
            first = ' '.join(map(str, BASE))
            second = '6 3 .54 90 120 45 .5'
            plan.write_text(f'30 2\n{first}\n{second}\n')
            def trial(cut, start, end):
                return (f'Plan 30 2\nSetting {first}\nSetting {second}\nWindow {start} {end}\n' +
                        ''.join(f'Gap 0 {i} {cut} 30 0 {cut+30000} 31000 still 0 {10-i} .2\n'
                                for i in range(2)) + 'Finished 1\n')
            run = trial(30000, 0, 1000000)
            results.write_text(run)
            fit(SimpleNamespace(plan=plan, results=results, output=selection))
            args = SimpleNamespace(plan=plan, results=results, selection=selection)
            results.write_text(trial(900000, 800000, 1100000))
            with self.assertRaisesRegex(ValueError, 'separate journey'):
                report(args)
            results.write_text(trial(1200000, 1100000, 1400000))
            report(args)
            for bad in (run.replace(second, first), run.replace('Finished 1', ''), run.replace('Plan 30', 'Plan 60'),
                        run.replace('Window 0', 'Window 30000')):
                results.write_text(bad)
                with self.assertRaises(ValueError):
                    checked(plan, results)

    def test_each_horizon_has_one_vote_and_badge_is_held_out(self):
        samples = {}
        for i in range(10):
            samples[Case(0, i, 30, 'phone', i, 30000, 'still')] = {0: (0, 100, .1), 1: (0, 50, .1)}
        samples[Case(0, 0, 60, 'phone', 0, 60000, 'moving')] = {0: (0, 50, .1), 1: (0, 100, .1)}
        samples[Case(0, 0, 60, 'badge', 0, 60000, 'moving')] = {0: (0, 999, .8), 1: None}
        self.assertEqual(losses(samples, 2)[1][0], 1.25)


if __name__ == '__main__':
    unittest.main()
