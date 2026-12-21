# SPDX-License-Identifier: GPL-3.0-only
import gzip
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'ridebook'))
from imu_events import (BIN, S, STEP, Block, Reference, alerts, blocks, discharge, evaluate, inspect,
                        match, reference_runs, signals, transitions)


def samples(n, start=0, step=S//25):
    for t in range(start, start+n*STEP+1, step):
        yield t, t+10, (0., 0., 9.8+.1*((t//BIN) % 2))


def label(t, speed, **extra):
    return dict(type='fix', elapsedNs=t*S, utcMs=t*1000, speedMps=speed, **extra)


class Rolling(unittest.TestCase):
    def test_fixed_bins_and_callback_time(self):
        for step in (S//25, S//100):
            first, second = blocks(samples(2, step=step))
            self.assertEqual((first.start, second.start, first.ready), (0, STEP, STEP+10))
            self.assertAlmostEqual(first.bounce, .1)
            self.assertAlmostEqual(first.swing, .1)
        sparse, = blocks(samples(1, step=S//100), S//25)
        self.assertAlmostEqual(sparse.bounce, .1)
        # A late callback delays the alert. Its measurement stays in its own bin.
        stream = list(samples(1))
        t, _, v = stream[-1]
        stream[-1] = (t, t+2*S, (9., 9., 9.))
        b, = blocks(stream)
        self.assertEqual(b.ready, STEP+2*S)
        self.assertAlmostEqual(b.bounce, .1)

    def test_sampling_gap_and_handling(self):
        before = list(samples(1))
        after = list(samples(1, start=10*S))
        a, b = blocks(before+after)
        self.assertEqual((a.start, b.start), (0, 10*S))
        with self.assertRaises(ValueError):
            list(blocks(after+before))
        quiet, = blocks((t, t, (9., 0., 0.) if t//BIN % 2 else (0., 9., 0.)) for t, _, _ in before)
        self.assertAlmostEqual(quiet.bounce, 0.)
        self.assertLess(abs(signals(quiet)['adjusted']), .01)
        self.assertGreater(signals(a)['adjusted'], .5)

    def test_change_needs_history_and_can_reverse(self):
        seq = [Block(t*STEP, (t+1)*STEP+5, 0., bounce, .05) for t, bounce in enumerate([.001]*4+[.1]*4+[.001]*4)]
        events = list(alerts(seq, 'adjusted', 3))
        self.assertEqual(events, [('depart', 6*STEP+5), ('stop', 10*STEP+5)])
        self.assertEqual(list(alerts(seq[:6], 'adjusted', 3)), events[:1])
        self.assertEqual(list(alerts(seq[:3]+seq[5:8], 'adjusted', 3)), [])

    def test_gps_is_a_separate_label(self):
        gps = [label(t, 0 if t < 16 or t >= 36 else 2 if t < 20 else 10) for t in range(60)]
        gps[14]['shared'] = True
        run, = reference_runs(Reference(gps, []), 0, 60000)
        self.assertNotIn((14*S, 0), run)
        self.assertEqual(list(transitions(run)), [('depart', 16*S), ('stop', 36*S)])
        for t in range(16, 20):
            gps[t]['shared'] = True
        a, b = reference_runs(Reference(gps, []), 0, 60000)
        self.assertFalse(list(transitions(a)))
        self.assertEqual(list(transitions(b)), [('stop', 36*S)])

    def test_alerts_are_used_once(self):
        run = [(t*S, 12 if t < 55 else 0) for t in range(150)]
        hits, other = match([run], [('depart', 8*S), ('stop', 60*S), ('stop', 66*S), ('depart', 70*S)])
        self.assertEqual(hits, [('stop', 55*S, 5.)])
        self.assertEqual(other, {('depart', 'uncertain'): 1, ('stop', 'unmatched'): 1, ('depart', 'unmatched'): 1})

    def test_contact_follows_alert_and_stays_within_leg(self):
        fixes = [label(i, 0 if i < 16 else 10) for i in range(50)]
        motion = [Block(t*STEP, (t+1)*STEP+5, 0., .001 if t < 5 else .1, .05) for t in range(16)]
        def event(*contacts):
            result = evaluate(fixes, motion, [(0, 50000)], 3, contacts=contacts)
            return result['trials']['adjusted']['events'][0]
        self.assertEqual(event(21*S, 32*S)['request_lag_s'], 16.)
        self.assertNotIn('request_lag_s', event(21*S, 50*S))
        self.assertEqual(event()['lag_s'], event(32*S)['lag_s'])

    def test_screen_off_uses_adjacent_endpoints(self):
        beats = [dict(bootNs=t*S, chargeUah=10000-i*500, interactive=i == 1, charging=i == 5)
                 for i, t in enumerate([0, 10, 20, 30, 60, 70, 80])]
        self.assertEqual(discharge(beats), dict(seconds=10., mAh=.5, mA=180.))
        self.assertIsNone(discharge(beats[:2])['mA'])

    def test_full_phone_stream_and_shared_exclusion(self):
        rows = [dict(type='start', bootNs=0)]
        rows.extend(label(i, 0) for i in range(11))
        rows.extend(dict(type='motion', sensor='accel', elapsedNs=t, bootNs=r, x=x, y=y, z=z)
                    for t, r, (x, y, z) in samples(3))
        rows.append(dict(type='assistHistory', bootNs=11*S, fixNs=4*S, id=1, utcMs=4000))
        with tempfile.TemporaryDirectory() as d:
            path = Path(d)/'trip.gz'
            with gzip.open(path, 'wt') as f:
                for r in rows:
                    print(json.dumps(r), file=f)
            result = inspect(path, [(0, 11000)])
        self.assertEqual(result['counts'], dict(stopped=2, shared_gps=1))
        self.assertEqual(result['trials']['adjusted']['depart']['matched'], 0)


if __name__ == '__main__':
    unittest.main()
