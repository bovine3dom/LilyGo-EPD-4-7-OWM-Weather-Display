# SPDX-License-Identifier: GPL-3.0-only
import unittest
from route_capacity import widths, compare


class Capacity(unittest.TestCase):
    def test_decide_before_references(self):
        self.assertEqual(widths([1]*6)['adaptive'], 6)
        self.assertEqual(widths([1, .01, .01])['adaptive'], 2)
        self.assertEqual(widths([1, .8, .2])['adaptive'], 3)
        rows = ['Capacity 6 120 1', 'Open 0 1 3 12 2 1 8 .1 4 .01 16',
                'Beam 0 1 0 8000 8000 0 3 .3 1 7 .9', 'Beam 0 1 0 60000 60000 0 5 .4', 'Finished 1']
        cost, scores, counts = compare([rows])
        self.assertEqual(cost['adaptive'][0][:4], (2, 12, 12, 0))
        self.assertEqual(cost['3'][0][3], 16)
        self.assertEqual(scores['phone', 'partial', 'all', 'adaptive'], [(3, .3)])
        self.assertEqual(scores['phone', 'partial', 'all', '6'], [(7, .9)])
        self.assertEqual(counts['phone_unpaired'], 1)
        self.assertEqual(counts['phone_missing_3'], 1)
        self.assertEqual(counts['phone_missing_2'], 0)
        for bad in (rows[:-1], rows[:3]+rows[2:], rows[:1]+rows[2:]):
            with self.assertRaises(ValueError):
                compare([bad])


if __name__ == '__main__':
    unittest.main()
