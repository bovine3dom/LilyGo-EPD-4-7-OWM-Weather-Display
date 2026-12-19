# SPDX-License-Identifier: GPL-3.0-only
from collections import Counter, defaultdict
import unittest

from reference_score import compare, samples


class Reference(unittest.TestCase):
    def setUp(self):
        self.rows = ['Support 0 3131 0 0 1 5 2 2 3 .39 .60 .1', 'Recorded all 0 3131 500000 1 205 .6']
        self.groups, self.counts = defaultdict(list), Counter()

    def test_strata_use_the_control(self):
        other = ['Support 0 3131 15 0 2 5 4 4 9 0 .30 .1', 'Recorded all 0 3131 500000 0 201 .55']
        compare(self.rows, other, self.groups, self.counts)
        self.assertEqual(self.counts['partial', 'complete'], 1)
        self.assertEqual(self.groups['partial', '300-599s', 'graph'], [((205., .6), (201., .55), .39, 0., 2, 4)])
        self.assertIn(('partial', 'all', 'expanded'), self.groups)

    def test_misses_are_counted(self):
        compare(self.rows, [self.rows[0], 'Recorded all 0 3131 500000 missing'], self.groups, self.counts)
        self.assertEqual(self.counts['partial', 'missing'], 1)
        self.assertFalse(self.groups)

    def test_mismatch_and_truncation(self):
        for rows in (self.rows[:1], self.rows*2, self.rows[1:]):
            with self.assertRaises(ValueError):
                list(samples(rows))
        with self.assertRaises(ValueError):
            compare(self.rows, [self.rows[0], self.rows[1].replace('500000', '3000')], self.groups, self.counts)
