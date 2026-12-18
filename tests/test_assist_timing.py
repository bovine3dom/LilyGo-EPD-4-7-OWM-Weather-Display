# SPDX-License-Identifier: GPL-3.0-only
import gzip
from contextlib import redirect_stdout
from io import BytesIO, StringIO
import json
import unittest
from assist_timing import ARMS, observations, summarize


def trace(*rows):
    return BytesIO(gzip.compress(b''.join(json.dumps(r).encode()+b'\n' for r in rows)))


def scores(call, offset, missing=None, partial=None):
    for i, _ in enumerate(ARMS):
        status = 'missing' if i == missing else f'{int(i == partial)} {call*10+i} 0.79'
        yield f'Score 0 {call} {i} 0 1700000001000 {offset} 1 0 140000 {status}'


class Timing(unittest.TestCase):
    def test_delivery_epoch_and_uncertainty(self):
        row = dict(type='fix', utcMs=1000, elapsedNs=12345678, bootNs=14345679, wallMs=3000,
                   lat=45, lon=9, accuracyM=700)
        self.assertEqual(list(observations(trace(row, row, dict(row, utcMs=1200, mock=True)))),
                         [(1000, 1003, 450000000, 90000000, 700, -1, -1)])
        with self.assertRaises(ValueError):
            list(observations(trace(dict(type='start', requestsOnly=True))))

    def test_overlap_and_partial(self):
        output = StringIO()
        with redirect_stdout(output):
            summarize([*scores(1, 150000), *scores(2, -30000, partial=1)])
        text = output.getvalue()
        self.assertIn('phone partial all targets 1 calls 1', text)
        self.assertIn('phone partial approach', text)
        self.assertIn('20.00', text)
        self.assertNotIn('phone complete', text)

    def test_budget_has_separate_receivers_and_counts(self):
        rows = [f'Budget 0 0 {i} {badge} 12345 0 0 1 800000 0 42 0.6'
                for badge in (0, 1) for i in range(3)]
        rows += ['Cost 0 1 6 4 1', 'Cost 1 1 5 4 2']
        output = StringIO()
        with redirect_stdout(output):
            summarize(rows)
        text = output.getvalue()
        self.assertIn('hold-90 requests=11 positions=8 held=3', text)
        self.assertIn('badge complete all targets 1 legs 1', text)
        self.assertIn('phone complete 600s+ targets 1 legs 1', text)
        self.assertNotIn('approach', text)

    def test_failure_is_separate_from_a_missed_search(self):
        output = StringIO()
        with redirect_stdout(output):
            summarize(scores(1, 0, missing=1))
        self.assertIn("('phone', 'early'): 1", output.getvalue())
        self.assertNotIn('targets', output.getvalue())
        with self.assertRaises(ValueError):
            summarize(list(scores(1, 0))[:-1])


if __name__ == '__main__':
    unittest.main()
