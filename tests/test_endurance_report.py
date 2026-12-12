# SPDX-License-Identifier: GPL-3.0-only
import unittest
from test_flight_report import row
from endurance_report import report


def event(t, flag, sleep, on, nap=0, cap=1500, boot=42, source=0, fix_s=-1):
    return row(12, t, flags=flag, x_m=sleep, y_m=on, station=nap, measured_dmps=cap,
               boot=boot, systems=source, course_deg=fix_s)


class EnduranceReport(unittest.TestCase):
    def test_clock_wrap_and_counters(self):
        start = 2**32-4000
        data = (event(start, 1, 0, 0) + event(start+5000, 2, 4000, 0, 1) +
                row(1, start+6010) + event(start+15000, 3, 4000, 10000, 1, fix_s=5) +
                event(start+20000, 5, 8000, 10000, 2, 1498))
        r, = report(data)['sessions']
        self.assertEqual((r['complete'], r['elapsed_s'], r['asleep_s'], r['receiver_on_s'], r['naps']), (True, 20, 8, 10, 2))
        self.assertEqual((r['windows'], r['useful'], r['median_first_fix_s'], r['gauge_drop_mAh']), (1, 1, 5, 2))
        self.assertEqual((r['asleep_pct'], r['receiver_off_pct']), (40, 50))

    def test_incomplete_capture_and_power_change(self):
        data = event(0, 1, 0, 0) + bytes(80) + event(1000, 4, 0, 1000)
        data += row(2, 22, boot=45) + event(30, 1, 0, 0, boot=45) + event(530, 5, 0, 500, boot=45, source=1)
        result = report(data); runs = result['sessions']
        self.assertEqual(result['damaged_slots'], 1)
        self.assertEqual([r['complete'] for r in runs], [False, False, True])
        self.assertEqual(runs[1]['timeouts'], 1)
        self.assertIsNone(runs[1]['asleep_pct'])
        self.assertIsNone(runs[1]['receiver_off_pct'])
        self.assertIsNone(runs[2]['gauge_drop_mAh'])
        self.assertEqual(report(row(1, 40))['sessions'], [])


if __name__ == '__main__':
    unittest.main()
