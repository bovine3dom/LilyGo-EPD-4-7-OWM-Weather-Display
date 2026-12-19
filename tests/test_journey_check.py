# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'ridebook'))
from journey_check import Capture, reconcile
from test_route_audit import row
from fusion_lab import ReceiptClock
from decode_flight import slots


class Exchange(unittest.TestCase):
    def setUp(self):
        self.log = Capture()
        self.log.observe(dict(type='start', bootNs=0, codeAudit=1))
        self.epoch = dict(bootNs=1, id=22, utcMs=1700000000000, sv=(1 << 31) | 2)
        self.log.observe(dict(type='assistCodes', locks=self.epoch['sv'], queued=False, **self.epoch))
        self.log.observe(dict(type='assistCodesAck', source=22, **dict(self.epoch, id=23), retry=True))

    def codes(self, status=1):
        header = row(23, 27, status, b'', groups=2)
        return header + b''.join(row(0, 28, status, b'', groups=2, sigma=i, listed=(2, 32)[i//2]) for i in range(4))

    def test_incomplete_and_duplicate_satellites(self):
        bad = row(0, 28, 1, b'', groups=2, sigma=2, listed=2)
        result = reconcile(self.log, self.codes()[:-160]+bad)
        self.assertEqual((result['fragmented_groups'], result['ack_without_sd'], result['eligible']), (1, 1, 0))

    def test_retry_and_later_orbit(self):
        result = reconcile(self.log, self.codes(3)+self.codes()+self.codes())
        self.assertEqual((result['later_resolved'], result['eligible'], result['retry_acks']), (1, 1, 1))
        self.assertEqual(result['pair_without_sd'], 0)
        self.assertEqual(result['still_unresolved'], 0)
        result = reconcile(self.log, self.codes(2))
        self.assertEqual((result['overlaps_solution'], result['eligible']), (1, 0))

    def test_older_phone_and_offscreen(self):
        log = Capture()
        self.assertIsNone(reconcile(log, b'')['pair_without_sd'])
        for i in range(4):
            log.observe(dict(type='beat', interactive=i == 2, assist=True, epochs=i*9,
                             bootNs=i*10**10, motionOverlapMs=i*9980))
        c = log.continuity()
        self.assertEqual((c['assist_offscreen_s'], c['raw_offscreen'], c['motion_offscreen_s']), (10., 9, 9.98))

    def test_clock_uses_only_prior_receipts_and_forgets_sleep(self):
        clock = ReceiptClock()
        def message(kind, flags=0):
            return next(slots(row(10, kind, flags, struct.pack('<IIIIII', 0, 0, 0, 400, 0, 700))))
        forecast = message(24)
        self.assertEqual(clock.time(forecast), 1700000000010)
        for flag in (3, 128):
            clock.observe(message(19, flag))
            self.assertIsNone(clock.offset)
        clock.observe(message(19, 2))
        self.assertEqual(clock.time(forecast), 1700000001100)
        clock.observe(message(13))
        self.assertIsNone(clock.offset)
