# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import os
from statistics import median
import unittest
import zlib
from decode_flight import slots
from test_flight_report import row
from shadow_report import report


def sample(flags=1, forecasts=0, counts=bytes(24), seen=6):
    data = bytearray(row(15, 12345, flags=flags, signals=72, good_signals=72, sats_used=0, quality=12,
                         sigma_m=1, listed=4, systems=forecasts, view=seen, date=7000, station=500,
                         x_m=12345678, y_m=-7654321, line=4, measured_chain_or_unused_m=6000))
    data[40:64] = counts
    data[76:] = zlib.crc32(data[:76]).to_bytes(4, 'little')
    return bytes(data)


class ShadowReport(unittest.TestCase):
    def test_separate_sources_and_drop_damage(self):
        lost = bytearray(sample())
        lost[45] ^= 128
        data = (row(9, 10) + sample() + sample(5) + sample(7) + sample(6, 1) + lost +
                sample(seen=3) + sample(counts=bytes([0, 1])+bytes(22)))
        a = report(data)
        self.assertEqual((a['epochs'], a['damaged_ride_rows'], a['invalid_shadow_rows']), (4, 1, 2))
        self.assertEqual(set(a['groups']), {'recent_fix/unchecked/reported', 'recent_fix/surface/reported',
                                            'receiver_reference/surface/reported', 'estimate/surface/includes_forecast'})
        self.assertEqual(a['worst_step_us'], 500)
        self.assertNotIn('12345678', str(a))
        self.assertNotIn('7654321', str(a))

    def test_live_bore_comparisons(self):
        def panel(flags, shift):
            return row(17, 1000, line=4, flags=flags, sigma_m=1, quality=0, listed=0, age_ms=100,
                       prior_chain_m=12036, measured_chain_or_unused_m=12036+shift)
        r = report(panel(7, -27) + panel(3, 11) + panel(0, 72) + panel(4, 1))
        self.assertEqual((r['epochs'], r['invalid_shadow_rows']), (0, 2))
        a = r['live']
        self.assertEqual((a['lit_vs_bore'], a['dark_vs_bore'], a['applied']), (1, 1, 2))
        self.assertEqual(a['median_shift_abs_m']['median'], 19)
        self.assertNotIn('12036', str(a))

    def test_compare_disagreements_only(self):
        counts = bytes([2, 1, 0, 1, 0, 1] + [1, 1, 0, 1, 0, 1] + [0]*12)
        a = report(sample(counts=counts))['groups']['recent_fix/unchecked/reported']
        self.assertEqual(a['centre']['clear']['strong_pct'], 50)
        self.assertEqual(a['vs_minus_2km']['clear']['strong_pct'], 100)
        self.assertEqual(a['vs_minus_2km']['blocked']['blank_or_zero'], 1)
        self.assertIsNone(a['vs_plus_2km']['blocked']['strong_pct'])
        self.assertEqual(a['vs_rotated']['epochs'], 0)

    @unittest.skipUnless('SHADOW_FIXTURE' in os.environ, 'set SHADOW_FIXTURE to the device test output')
    def test_firmware_fixture(self):
        data = Path(os.environ['SHADOW_FIXTURE']).read_bytes()
        a = report(data)
        self.assertEqual((a['epochs'], a['invalid_shadow_rows']), (1, 0))
        v = a['live']
        self.assertEqual((v['panels'], v['applied'], v['opposite_bearings'], v['angular_contrasts']), (2, 2, 0, 2))
        shifts = [abs(r.measured_chain_or_unused_m - r.prior_chain_m)
                  for r in slots(data) if r and r.kind == 17 and r.flags & 1]
        self.assertEqual(len(shifts), 2)
        self.assertLess(shifts[0], shifts[1])
        self.assertEqual(v['median_shift_abs_m']['median'], median(shifts))
        b = a['groups']['recent_fix/surface/includes_forecast']
        self.assertEqual((b['bearings'], b['forecasts']), (4, 1))
        self.assertEqual(b['centre']['clear']['at_least_25'], 2)
        self.assertEqual(b['vs_minus_2km']['clear']['at_least_25'], 1)
        self.assertEqual(b['vs_plus_2km']['epochs'], 0)
        self.assertEqual(b['vs_rotated']['blocked']['blank_or_zero'], 1)


if __name__ == '__main__':
    unittest.main()
