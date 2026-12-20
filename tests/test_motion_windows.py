# SPDX-License-Identifier: GPL-3.0-only
from io import StringIO
from unittest import TestCase

from motion_windows import prepare


class Samples(TestCase):
    def source(self, change=None):
        rows = ['A 5000 0 1', '0 30000 -1 0 0 "-"']
        for t in range(0, 30000, 1000):
            speed = 5 if t != change else 60
            rows.append(f'P {t} {t+100} 10 20 3 {speed} 30')
        return StringIO('\n'.join(rows)+'\n')

    def test_speeds_do_not_leak(self):
        def activity(change):
            return [r for r in prepare(self.source(change)) if r.startswith('D ')][1:]
        self.assertEqual(activity(0), activity(15000))  # references
        self.assertEqual(activity(0), activity(7000))   # potential input
        self.assertNotEqual(activity(0), activity(6000))
        data = list(prepare(self.source()))
        times = {int(r.split()[1]) for r in data if r.startswith('P ')}
        self.assertTrue({0, 15000} <= times)
        self.assertEqual(len(activity(0)), 6)
        for row in activity(0):
            start, end, ready = map(int, row.split()[1:4])
            self.assertFalse(times.intersection([start, end]))
            self.assertGreaterEqual(ready, end+100)

    def test_windows(self):
        for text in ['P 5000 0 1\n', 'A 5000 0 1\n0 3000 -1 0 0 "-"\n',
                     'A 5000 0 1\n0 3000 -1 0 0 "-"\nM 1\n']:
            with self.assertRaises(ValueError):
                list(prepare(StringIO(text)))
