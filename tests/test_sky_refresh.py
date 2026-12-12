# SPDX-License-Identifier: GPL-3.0-only
import os
from pathlib import Path
import struct
import unittest
import numpy as np
from test_acquisition import rf
from test_raw_gnss import chunks, BOOT
from test_flight_report import row
from sky_refresh import SITES, angles, unit, replay


def constellation(t, az, el, sv=2, flags=0xc0):
    p = struct.pack('<IBBBxBBBBBbhf', t, 1, 0, 0, 1, sv, flags, 1, 32, el, az, 0.)
    return rf(t, kind=11, receiver_tod_ms=t) + chunks('gps', p, ms=t, tag=t)


class Refresh(unittest.TestCase):
    def test_wrap(self):
        a = np.array([[0, 15], [359, 85], [240, -30], [120, 45]])
        np.testing.assert_allclose(angles(unit(a)), a, atol=1e-8)

    @unittest.skipUnless('SKY_BIN' in os.environ, 'set SKY_BIN to the host tools directory')
    def test_predict_before_reading(self):
        probe = Path(os.environ['SKY_BIN'])/'sky_probe'
        def run(blob):
            return replay(probe, blob, SITES['Engelberg'])
        first = constellation(0, 78, 82)
        second = constellation(900000, 104, 77)
        last = constellation(1800000, 117, 71)
        self.assertEqual(run(first + second)['predictions'], 0)
        self.assertEqual(run(first + second + last)['within_5_deg_pct'], 100)
        self.assertEqual(run(first + second + constellation(1800000, 20, 10))['within_5_deg_pct'], 0)
        for boundary in (bytes(80), row(12, 1000000, boot=BOOT, flags=1), row(13, 1000000, boot=BOOT)):
            self.assertEqual(run(first + second + boundary + last)['predictions'], 0)
        self.assertEqual(run(first + constellation(900000, 104, 77, flags=0xd0) + last)['predictions'], 0)
        self.assertEqual(run(b'')['opportunities'], 0)


if __name__ == '__main__':
    unittest.main()
