# SPDX-License-Identifier: GPL-3.0-only
import gzip
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'ridebook'))
from imu_events import (BIN, S, STEP, Block, Reference, alerts, blocks, discharge, evaluate, inspect,
                        match, reference_runs, screen_off, signals, transitions)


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

    @unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'requires JDK 11 or later')
    def test_sidecar_detector_on_delayed_batches(self):
        app = Path(__file__).resolve().parents[1] / 'android/rail-sidecar'
        data = []
        for start, step, modes in [(S, S//50, 'qrhq'), (120*S, S//25, 'rq')]:
            for t, _, v in samples(8*len(modes), start, step):
                # Eight blocks per mode: quiet, rolling or phone rotation.
                mode = modes[min((t-start)//(8*STEP), len(modes)-1)]
                if mode == 'q':
                    v = (0., 0., 9.8)
                if mode == 'h' and (t//BIN)%2:
                    v = (v[2], 0., 0.)
                data.append((t, (t//(12*S)+1)*12*S, v))
        stream = [(0, 0, (1., 1., 1.)), data[0], (S+1, 2*S, (float('nan'), 0., 1.)), *data, data[1]]
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(['javac', '--release', '11', '-d', tmp,
                            app / 'src/org/railbadge/sidecar/RollingDetector.java',
                            app / 'test/RollingProbe.java'], check=True)
            test = subprocess.run(['java', '-ea', '-cp', tmp, 'org.railbadge.sidecar.RollingProbe'],
                                  input=b''.join(struct.pack('>qq3d', t, receipt, *v) for t, receipt, v in stream),
                                  capture_output=True, check=True)
        reference = list(blocks(data))
        self.assertEqual(list(map(int, test.stderr.splitlines()[-1].split())),
                         [len(data), 4, 1, len(reference), len(data)-2])
        rows = test.stdout.splitlines()
        self.assertEqual(len(rows), len(reference))
        changes = []
        for item, line in zip(reference, rows):
            start, ready, raw, bounce, swing, score, mean, event = line.split()
            self.assertEqual((item.start, item.ready), (int(start), int(ready)))
            for value, actual in zip([item.vibration, item.bounce, item.swing, signals(item)['adjusted']],
                                     [raw, bounce, swing, score]):
                self.assertAlmostEqual(value, float(actual))
            if int(event):
                changes.append(('depart' if int(event) > 0 else 'stop', int(ready)))
        self.assertEqual(changes, list(alerts(reference, 'adjusted', 7, .3)))
        self.assertEqual([kind for kind, _ in changes], ['depart', 'stop', 'stop'])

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

    def test_batched_monitor_and_control_use_same_power_edges(self):
        def edge(seconds, on, charge):
            return dict(type='power', bootNs=seconds*S, edge='android.intent.action.SCREEN_'+('ON' if on else 'OFF'),
                        uptimeMs=seconds*200, charging=False, chargeUah=charge, interactive=on)
        off, on = edge(2, False, 12000), edge(52, True, 11000)
        motion = [dict(type='rollingStart', bootNs=S, sinceNs=S, blocks=7, threshold=.3)]
        for i in range(16):
            b = Block(S+i*STEP, S+((i//4)+1)*12*S, .02, .001 if i < 8 else .1, .05)
            row = dict(type='rolling', startNs=b.start, readyNs=b.ready, bootNs=b.ready, samples=150,
                       vibration=b.vibration, bounce=b.bounce, swing=b.swing, score=signals(b)['adjusted'])
            if i == 12:
                row['change'] = 1
            motion.append(row)
        motion.append(dict(type='rollingEnd', bootNs=53*S, untilNs=53*S, samples=2410, partialSamples=10, blocks=16))
        def replay(data):
            with tempfile.TemporaryDirectory() as d:
                path = Path(d)/'trip.gz'
                rows = [dict(type='start', bootNs=1, trainMotion=bool(data), requestsOnly=True), off, *data, on]
                with gzip.open(path, 'wt') as f:
                    for r in sorted(rows, key=lambda x: x['bootNs']):
                        print(json.dumps(r), file=f)
                with self.assertRaises(ValueError):
                    inspect(path, [(0, 100000)])
                return inspect(path)
        baseline, train = replay([]), replay(motion)
        self.assertNotIn('monitor', baseline)
        report = train['monitor']
        self.assertEqual((report['samples_per_s'], report['max_lag_s'], report['uncovered_s']), (50., 9., 4.))
        self.assertTrue(report['counts_match'] and report['changes_match'])
        self.assertEqual((report['score_errors'], report['rolling'], report['quiet']), (0, 1, 0))
        for data, covered in ((baseline, 0.), (train, 47.)):
            self.assertEqual(data['screen_off'], [dict(seconds=50., awake_s=10., mAh=1., mA=72.,
                                                       covered_s=covered, assist_gps_s=0.)])
        motion[3]['score'] *= -1
        motion[3]['change'] = -1
        motion[-1]['samples'] += 10
        broken = replay(motion)['monitor']
        self.assertFalse(broken['changes_match'] or broken['counts_match'])
        self.assertEqual(broken['score_errors'], 1)
        self.assertFalse(replay(motion[:1])['monitor']['closed'])
        self.assertEqual(list(screen_off([off, dict(edge='plug'), on], [], [])), [])
        for event in (dict(off, charging=True), dict(off, chargeUah=-1), dict(off, chargeUah=8000)):
            row, = screen_off([event, on], [], [(0, 6*S), (55*S, 68*S)])
            self.assertEqual(row['assist_gps_s'], 4.)
            self.assertIsNone(row['mA'])

    def test_compact_measurements_can_use_independent_gps(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d)/'ride.gz'
            rows = [dict(type='start', bootNs=0, trainMotion=True),
                    dict(type='rollingStart', sinceNs=0, blocks=7, threshold=.3),
                    dict(type='rolling', startNs=S, readyNs=8*S, samples=100,
                         vibration=0., bounce=0., swing=0., score=-1.)]
            rows += [label(t, 0) for t in range(10)]
            with gzip.open(path, 'wt') as f:
                for r in rows:
                    print(json.dumps(r), file=f)
            report = inspect(path, [(0, 10000)])
            self.assertEqual(report['counts'], dict(stopped=1))
            self.assertEqual(report['monitor']['median_lag_s'], 4.)
            with self.assertRaises(ValueError):
                inspect(path, [(0, 10000)], period=20_000_000)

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
