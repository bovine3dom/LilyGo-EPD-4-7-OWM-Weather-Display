# SPDX-License-Identifier: GPL-3.0-only
from dataclasses import replace
from io import StringIO
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

from imu_stress import perturb
from route_boost import LIMIT, Trial, correction, disjoint, fit, inputs, mix, scaled, shrink


def sample(i):
    # Two point masses 100 m apart. The measured outcome depends on speed.
    fast = i % 2
    tick = i*120000
    return Trial(tick, False, tick+30000, 30000, True, 2, .2, .5,
                 100.*fast, 100.*(1-fast), 100., (fast, 1-fast, 1-fast, fast),
                 (0, 100*fast, 9, 42, 500, 1400, 10, 3000, 500))


class RouteBoost(unittest.TestCase):
    def test_energy_identity_and_gradient(self):
        for r in (sample(0), sample(1)):
            for change in (-1, 0, .4):
                w = mix(r.prior, change)
                expected = 100*(1-w)**2 if r.head else 100*w*w
                self.assertAlmostEqual(r.score(w)[0], expected)
                h = .00001
                diff = [r.score(mix(r.prior, change+b))[0] for b in (-h, h)]
                self.assertAlmostEqual(r.gradient(w)[0], (diff[1]-diff[0])/(2*h))
        self.assertEqual(mix(0, 1), 0)
        self.assertEqual(mix(1, -1), 1)
        self.assertEqual(correction([(0, 0, 32000, -32000)], sample(1).features), 1)

    def test_separate_recordings_and_immutable_labels(self):
        rows = [sample(i) for i in range(30)]
        with self.assertRaises(ValueError):
            disjoint(rows[:15], rows[12:])
        disjoint(rows[:15], rows[15:])
        with self.assertRaisesRegex(ValueError, 'twelve'):
            fit(rows[:3]*100)
        self.assertEqual(fit(rows), fit(rows+[replace(r, badge=True, head=r.tail, tail=r.head) for r in rows]))
        self.assertLess(correction(fit(rows), rows[0].features), 0)
        self.assertGreater(correction(fit(rows), rows[1].features), 0)

    def test_validate_strength_on_distinct_legs(self):
        rows = [replace(sample(i), leg=(0, i//20)) for i in range(40)]
        self.assertEqual(shrink(rows), 1)
        # Opposite relationships on the two legs favour the original odds.
        flipped = rows[:20]+[replace(r, head=r.tail, tail=r.head) for r in rows[20:]]
        self.assertEqual(shrink(flipped), 0)
        self.assertEqual(correction(scaled(fit(rows), 0), rows[0].features), 0)
        with self.assertRaisesRegex(ValueError, 'separate legs'):
            shrink(rows[:20])
        with self.assertRaisesRegex(ValueError, 'Overlapping'):
            shrink(rows+[replace(rows[0], leg=(0, 1))])

    def test_pair_only_uses_features_known_at_launch(self):
        row = 'Beam 0 120000 0 150000 31000 1 2 .3 .5 11 12 4 .3 .6 .7 .8 0 300 10 5 200 300 29 1200 240\n'
        text = 'Bank 2 120 1\n' + row + 'Finished 1\n'
        self.assertEqual(inputs(StringIO(text))[0][0].features[0], 0)
        later = row.replace('150000 31000', '180000 61000')
        self.assertEqual(len(inputs(StringIO(text.replace(row, row+later)))[0]), 2)
        with self.assertRaisesRegex(ValueError, 'launch features'):
            inputs(StringIO(text.replace(row, row+later.replace(' 300 ', ' 301 '))))
        for bad in (text.replace(' 0 300 ', ' 31 300 '), text.replace(row, row+row),
                    text.replace('Finished 1', ''), text.replace('31000', '29000')):
            with self.assertRaises(ValueError):
                inputs(StringIO(bad))

    def test_integer_inference(self):
        model = fit([sample(i) for i in range(30)])
        self.assertLessEqual(len(model), LIMIT)
        path = Path(__file__).with_name('route_weight_probe.cpp')
        with tempfile.TemporaryDirectory() as work:
            exe, weights = Path(work)/'probe', Path(work)/'weights'
            weights.write_bytes(b''.join(struct.pack('<Hhhh', *node) for node in model))
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-DROUTE_WEIGHT_HOST',
                            str(path), '-o', str(exe)], check=True)
            data = [sample(i).features for i in range(2)] + [(n,)*9 for n in (-32768, 0, 32767)]
            values = '\n'.join(' '.join(map(str, x)) for x in data)
            output = subprocess.check_output([exe, weights], input=values, text=True)
            for x, line in zip(data, output.splitlines(), strict=True):
                change, mass = map(float, line.split())
                self.assertEqual(change, correction(model, x))
                self.assertAlmostEqual(mass, mix(.2, change), places=6)


class MotionStress(unittest.TestCase):
    def test_clock_gaps_and_sign(self):
        lines = ['I 300 K 5000 0 1', '0 300000 0 0 1 "-"', 'P 4000 4100 0 0 5 4 15',
                 'K 1000 4000 4100 3 0 0 0 2', 'K 62000 65000 65200 1 2 0 0 2']
        out = list(perturb(lines, .5, 90, 45, 60))
        self.assertEqual(lines[:3], out[:3])
        self.assertEqual(out[3], 'K 1000 4000 4100 94.5 45.0 0 0 2')
        self.assertEqual(out[4], 'K 62000 65000 65200 -57.5 32.0 0 0 2')
        with self.assertRaises(ValueError):
            list(perturb(['I 300 M 5000 0 1']))


if __name__ == '__main__':
    unittest.main()
