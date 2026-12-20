# SPDX-License-Identifier: GPL-3.0-only
import base64
import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from range_replay import experiment, forecast, latency, locked_epoch, trials
from test_phone_gnss import block, slot
from utc_windows import instant


class RangeReplay(unittest.TestCase):
    def test_forecast_at_receipt(self):
        page = dict(type='assistReply', issuedUtc=1797396882, forecastUtc=1797501000,
                    records=1, forecastCasic=base64.b64encode(bytes(82)).decode(),
                    wallMs=1797501000500, bootNs=1234567890)
        with tempfile.TemporaryDirectory() as work:
            phone, wire = (Path(work) / p for p in ('phone.gz', 'signals'))
            phone.write_bytes(block(page, dict(page, wallMs=1797511000000)))
            with patch('range_replay.encoder'), patch('range_replay.subprocess.run') as run:
                run.return_value.stdout = b''
                experiment(phone, '2026-12-17T10:00:00Z', '2026-12-17T10:10:00Z', wire, [])
            self.assertEqual(wire.read_bytes(),
                             struct.pack('<IBIIB', 1234, 0, 1797396882, 1797501000, 1) + bytes(82))
            with self.assertRaises(ValueError):
                forecast(dict(page, records=2))

    def test_locks_with_unresolved_time(self):
        lock = dict(system=1, hz=1575420000, code='C', sv=28, state=17, txNs=1200, txSigmaNs=33, offsetNs=0)
        raw = dict(clock=dict(elapsedNs=5010000000), bootNs=5110000000, wallMs=1700000000000,
                   signals=[lock, dict(lock, sv=4, state=19), dict(lock, state=16409, txNs=56004929894085),
                            dict(lock, sv=11, state=0), dict(lock, sv=2, code='Q')])
        utc, rows = locked_epoch(raw)
        self.assertEqual(utc, 1699999999900)
        self.assertEqual([(m['sv'], m['state']) for m in rows], [(4, 19), (28, 16409)])
        raw['clock']['elapsedNs'] = 1
        self.assertEqual(locked_epoch(raw)[0], raw['wallMs'])

    def test_blind_window(self):
        seeds = {0: (0,), 30000: (30000,), 60000: (60000,)}
        targets = {149999: (1,), 150000: (2,), 209999: (3,), 240000: (4,)}
        # The burst includes its start and excludes its end. The same applies
        # to the reference window. All positions inside a burst stay hidden.
        rows = list(trials(seeds, targets, [120000, 165000]))
        self.assertEqual(rows, [b'0 150000 2 0\n', b'30000 209999 3 1\n'])
        self.assertEqual(len(list(trials({0: (1,), 5: (2,)}, {150010: (8,)}, []))), 1)

    def test_callback_and_horizon(self):
        self.assertEqual(latency(dict(bootNs=6000001), dict(elapsedNs=4000000)), 3)
        self.assertEqual(latency(dict(wallMs=600, utcMs=400), {}), 200)
        self.assertEqual(latency(dict(wallMs=600), {}, 500), 100)
        rows = list(trials({0: (0,)}, {150000: (2,), 300000: (3,), 329999: (4,)}, [], 300))
        self.assertEqual(rows, [b'0 300000 3 1\n'])
        with self.assertRaises(ValueError):
            list(trials({}, {}, [], 130))

    def test_independent_receiver(self):
        start, end = '2026-12-13T10:00:00Z', '2026-12-13T10:04:00Z'
        t = instant(start)
        fix = dict(type='fix', utcMs=t, lat=47, lon=9, accuracyM=300, speedMps=22, bearingDeg=180,
                   speedSigmaMps=7.25, wallMs=t)
        with tempfile.TemporaryDirectory() as work:
            phone, ride, wire = (Path(work) / p for p in ('phone.gz', 'badge.ride', 'signals'))
            phone.write_bytes(block(dict(fix, utcMs=t-50), fix, dict(fix, utcMs=t+122000, mock=True),
                                    dict(fix, utcMs=t+151000, accuracyM=5)))
            args = dict(sigma_m=20, x_m=123, y_m=-234)
            ride.write_bytes(slot(150, 1, utc=t//1000+150, flags=64, **args) +
                             slot(151, 2, utc=t//1000+151, **args) +
                             slot(152, 1, utc=t//1000+152, **args))
            with patch('range_replay.encoder'), patch('range_replay.subprocess.run') as run:
                run.return_value.stdout = b''
                sample = experiment(phone, start, end, wire, [ride]).split()
                self.assertEqual(sample[0], str(t).encode())
                self.assertEqual(sample[6:], [str(t+152000).encode(), b'123', b'-234', b'20', b'1'])
                self.assertEqual(run.call_args.kwargs['input'], b'')
                quality = experiment(phone, start, end, wire, [ride], graph=True, quality=True).split()
                self.assertEqual(quality[6:8], [b'7.25', b'-1'])
                self.assertEqual(quality[:6] + quality[8:], sample)


if __name__ == '__main__':
    unittest.main()
