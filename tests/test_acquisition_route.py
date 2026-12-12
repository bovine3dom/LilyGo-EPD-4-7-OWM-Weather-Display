# SPDX-License-Identifier: GPL-3.0-only
import unittest
from types import SimpleNamespace
from test_acquisition import rf, sample, UTC
from acquisition import packets, segments, radio
from acquisition_route import ROOT, SURFACE, TUNNEL, UNKNOWN, analyze, field_lines, offsets, patterns
from rail_shadows import Shadow


def synthetic(pairs, departure, times, skip=()):
    out = []
    for t in times:
        weak = any(i not in skip and a <= t - departure < b for i, (a, b) in enumerate(pairs))
        out.append(rf(t * 1000, 'weak' if weak else 'strong'))
    return b''.join(out)


class Alignment(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.line = next(l for l in field_lines(ROOT / 'travel.bin', ROOT / 'swiss.bin') if l.path.title == 'Engelberg')
        cls.outbound = patterns(cls.line, 20261212, 'Luzern', 'Engelberg')
        cls.home = patterns(cls.line, 20261212, 'Engelberg', 'Luzern')

    def test_schedule(self):
        plan = max(self.outbound, key=lambda a: len(a.services))
        self.assertGreater(len(plan.services), 1)
        self.assertEqual(len(plan.pairs), 4)
        self.assertAlmostEqual(plan.pairs[-1][1] - plan.pairs[-1][0], 500, delta=2)
        self.assertEqual(plan.state(2000, 30), TUNNEL)
        self.assertEqual(plan.state(plan.pairs[1][0] - 5, 10), UNKNOWN)
        self.assertEqual(plan.state(1000, 20), SURFACE)
        self.assertEqual(plan.state(-10, 0), UNKNOWN)
        self.assertEqual(patterns(self.line, 19850101, 'Luzern', 'Engelberg'), [])

    def test_directions_unanchored(self):
        for options in (self.outbound, self.home):
            plan = max(options, key=lambda a: len(a.services))
            for missed in ((), (1,)):
                ride = synthetic(plan.pairs, 72, range(0, 3020, 10), missed)
                segment, = segments(ride)
                result = analyze(options, segment)
                fit = result['patterns'][options.index(plan)]['free_fit']
                self.assertEqual(fit['paired'], 4 - len(missed))
                self.assertAlmostEqual(fit['best_departure_s'], 72, delta=10)
                anchored = analyze([plan], segment, departure=72)['patterns'][0]['reception']
                self.assertGreater(anchored[SURFACE]['strong'], 10)
                self.assertGreater(anchored[TUNNEL]['weak'], 10)
                self.assertFalse(anchored[SURFACE]['weak'])
                expected = sum(any(plan.pairs[i][0] + 30 <= t - 72 <= plan.pairs[i][1] - 30 for i in missed)
                               for t in range(0, 3020, 10))
                self.assertEqual(anchored[TUNNEL]['strong'], expected)
                with self.assertRaises(ValueError):
                    analyze([plan], segment, service=plan.services[0][0])

    def test_tentative_clock_vs_service(self):
        plan = max(self.outbound, key=lambda a: len(a.services))
        train, start = plan.services[0]
        # Align the synthetic clock one minute into the selected service, with a 10 s assumed delay.
        t = 1000 * (start - UTC + 70)
        segment, = segments(b''.join(sample(t + dt) for dt in (0, 65000, 130000)))
        r = analyze([plan], segment, service=train, delay=10)
        self.assertAlmostEqual(r['patterns'][0]['assumed_departure_s'], -60, delta=0.1)
        with self.assertRaises(ValueError):
            analyze([plan], segment, service=train, delay=86400)

    def test_retained_time_conflict_needs_an_explicit_departure(self):
        plan = max(self.outbound, key=lambda a: len(a.services))
        train, start = plan.services[0]
        t = 1000 * (start - UTC)
        segment, = segments(rf(t, utc=start + 4934) + b''.join(sample(t + dt) for dt in (0, 65000, 130000)))
        with self.assertRaisesRegex(ValueError, 'departure-s'):
            analyze([plan], segment, service=train)
        result = analyze([plan], segment, departure=10)
        self.assertEqual(result['patterns'][0]['assumed_departure_s'], 10)

    def test_constant_bad_signal_or_single_fade(self):
        plan = max(self.home, key=lambda a: len(a.services))
        for pairs in (plan.pairs[:1], [(0, 3000)], []):
            segment, = segments(synthetic(pairs, 0, range(0, 2900, 15)))
            self.assertIsNone(offsets(radio(segment)[1], plan))

    def test_preserve_ties_and_reject_wrong_spacing(self):
        pair = lambda t:Shadow((t-5, t+5), (t+45, t+55))
        plan = SimpleNamespace(pairs=[(100, 150), (300, 350), (500, 550)], coverage=[(0, 600)])
        fit = offsets([pair(100), pair(300)], plan)
        self.assertEqual(len(fit['same_count_bands_s']), 2)
        self.assertIsNone(offsets([pair(100), pair(900)], plan))

    def test_skyline_and_rotated_control(self):
        import numpy as np
        from gnss_skyline import classify, fraction, compare_sky, Terrain
        class Flat(Terrain):
            def heights(self, x, y):return np.ones_like(x)
        self.assertEqual(fraction(Flat(None).skyline(8, 47)), 1.)
        ridge = np.zeros(72)
        ridge[10:20] = 60
        self.assertAlmostEqual(fraction(ridge), 1 - 10 * np.sin(np.pi / 3) / 72)
        self.assertEqual(classify(np.array([ridge]), 70, 57), 'uncertain')
        self.assertEqual(classify(np.array([ridge]), 360, 20), 'clear')
        plan = self.outbound[0]
        segment, = segments(sample(0))
        data = compare_sky(SimpleNamespace(skyline=lambda *p:ridge), plan, packets(segment)[0], -1300, 30)
        self.assertEqual(data['skipped']['gps'], 2)
        self.assertEqual(data['counts']['gps:mapped:blocked']['at25'], 2)
        self.assertEqual(data['counts']['gps:rotated_180:clear']['at25'], 2)


if __name__ == '__main__':
    unittest.main()
