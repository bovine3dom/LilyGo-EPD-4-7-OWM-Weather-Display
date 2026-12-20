# SPDX-License-Identifier: GPL-3.0-only
from io import StringIO
from unittest import TestCase
from gap_report import read, scores, speeds, report


FIX = """Support 0 401000 0 0 1 4 2 2 3 .03 .2 0
Branch 0 401000 18 2 .3 .2 15
Branch 0 401000 18 2 .7 .6 12
Gap 0 401000 0 0 12 30 .65 .2 .04
Recorded all 0 401000 400000 1 100 .96 -1 .02 .1 .04 -1 12 10
"""


class GapReport(TestCase):
    def test_labels_only_after_scoring(self):
        _, _, _, tags, result, *_ = next(read(StringIO(FIX), [(0, 402000, (18, 2))],
                                               speeds(['P 401100 401100 0 0 4 0 0'])))
        self.assertTrue({'progress:ahead', 'low-platform-mass', 'service:dominant'} <= set(tags))
        self.assertEqual(result, (100, .96))
        a = list(read(StringIO(FIX)))[0]
        self.assertEqual(a[4], result)
        self.assertNotIn('low-platform-mass', a[3])
        self.assertNotIn('slow', list(read(StringIO(FIX), speed=speeds(['P 403000 0 0 0 4 0 0'])))[0][3])

    def test_fork_and_gap_are_distinct(self):
        line = FIX.replace('0 12 30 .65 .2', '0 500 30 0 0')
        self.assertIn('geometry:missing-path', list(read(StringIO(line)))[0][3])
        line = line.replace('0 500 30', '800 500 30').replace('-1 12 10', '-1 inf 10')
        self.assertIn('geometry:outside-windows', list(read(StringIO(line)))[0][3])

    def test_missing_and_pair_checks(self):
        self.assertIsNone(list(read(StringIO(FIX.split('1 100 .96')[0]+'missing\n')))[0][4])
        with self.assertRaises(ValueError):
            list(read(StringIO(FIX+FIX)))
        with self.assertRaises(ValueError):
            report(StringIO(FIX), trial=scores(StringIO(FIX.replace('400000','390000')), 'all'))
        with self.assertRaises(ValueError):
            list(read(StringIO(FIX.split('Gap')[0])))
