# SPDX-License-Identifier: GPL-3.0-only
import argparse
from contextlib import redirect_stdout
import io
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'ridebook'))
from stop_survival import calls, evaluate, exposure, fit, main, public_stop, quantile


class StopSurvival(unittest.TestCase):
    def test_weight_by_observable_span(self):
        data = {0: 90, 60: 3, 180: 1}
        self.assertEqual(exposure(data, 0), 360)
        self.assertEqual(exposure(data, 60), 120)
        self.assertEqual(exposure(data, 120), 60)
        with self.assertRaises(ValueError):
            fit(data)

    def test_csv_and_date_split(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d)/'visits.csv'
            p.write_text('dwell_s\n30\n60\n30\n')
            self.assertEqual(calls(p), {30: 2, 60: 1})
            p.write_text('dwell,count\n0.5,2\n1,1\n')
            self.assertEqual(calls(p), {30: 2, 60: 1})
            with redirect_stdout(io.StringIO()), self.assertRaisesRegex(ValueError, 'once'):
                main(argparse.Namespace(fit=[p], check=[p], darwin=None))
            q = Path(d)/'training.csv'
            q.write_text('dwell_s,count\n60,500\n3600,1\n')
            with redirect_stdout(io.StringIO()) as out:
                main(argparse.Namespace(fit=[q], check=[p], darwin=Path(d)))
            self.assertIn('0 2.0 0.0 public', out.getvalue())
            self.assertIn('600 no exposure', out.getvalue())

    def test_interpolation_inverse_and_tail(self):
        knots = fit({60: 100, 120: 50, 180: 1, 3600: 2})
        survival = lambda t: public_stop(knots, t)
        self.assertEqual(survival(0), 1)
        self.assertAlmostEqual(survival(90), (knots[1]+knots[2])/2)
        for p in (.1, .5, .99999):
            self.assertAlmostEqual(survival(quantile(survival, p)), 1-p)
        self.assertGreater(survival(100000), 0)

    def test_conditional_score(self):
        # A uniform residual over one minute has expected CRPS 60/6.
        # A vanishingly rare long wait preserves a continuous fitted tail.
        knots = fit({60: 500000, 3600: 1})
        results = list(evaluate({60: 1}, knots, 0))
        _, score, coverage = results[1]
        self.assertEqual(results[1][1:], results[2][1:])
        self.assertAlmostEqual(score, 10, delta=.01)
        for actual, expected in zip(coverage, (50, 80, 90, 95)):
            self.assertAlmostEqual(actual, expected, delta=.02)


if __name__ == '__main__':
    unittest.main()
