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

    def test_wake_diagnostics(self):
        old = report(event(1000, 1, 0, 0))['sessions'][0]
        self.assertIsNone(old['nap_failures'])
        self.assertIsNone(old['other_wakes'])
        data = (row(12, 1000, flags=1, predicted_dmps=0, delay_s=0, x_m=0, y_m=0) +
                row(12, 6000, flags=5, predicted_dmps=2, delay_s=1, x_m=1700, y_m=0))
        result, = report(data)['sessions']
        self.assertEqual((result['nap_failures'], result['other_wakes']), (2, 1))

    def test_cpu_naps_can_overlap_receiver_time(self):
        data = (row(21, 0, flags=1, x_m=0, y_m=0, receiver_tod_ms=0, age_ms=0) +
                event(0, 1, 0, 0) + event(3600000, 4, 3210000, 590000, cap=1484) +
                row(21, 3610000, flags=5, x_m=40, y_m=180, receiver_tod_ms=240000,
                    age_ms=6000, station=7, measured_chain_or_unused_m=4, prior_chain_m=6) +
                event(3610000, 5, 3220000, 600000, source=1))
        s, = report(data)['sessions']
        self.assertEqual((s['quiet_mean_mA'], s['quiet_samples'], s['mean_battery_mA']), (4.5, 40, 16))
        self.assertEqual((s['quiet_sleep_s'], s['powered_sleep_s'], s['snapshots'], s['draw_s']), (2980, 240, 7, 6))
        self.assertIsNone(s['gauge_drop_mAh'])
        legacy = report(event(0, 1, 0, 0) + event(30000, 5, 25000, 15000))['sessions'][0]
        self.assertEqual(legacy['receiver_on_s'], 15)
        self.assertNotIn('quiet_mean_mA', legacy)

    def test_receiver_start_paths(self):
        def paired(t, flag, count, path=0, fix_s=-1):
            return (row(21, t, flags=flag, listed=254, candidates=count, quality=path) +
                    event(t, flag, 0, t, fix_s=fix_s))
        data = (paired(0, 1, 0) + paired(30000, 3, 0, 0, 23) + paired(60000, 3, 1, 1, 10) +
                paired(90000, 3, 2, 2, 22) + paired(150000, 4, 3, 2) +
                paired(160000, 3, 4, 1) + paired(170000, 5, 4, 2))
        data += paired(180000, 1, 0) + paired(190000, 5, 0)
        a, b = report(data)['sessions']
        self.assertEqual((a['hot_starts'], a['hot_fallbacks']), (4, 2))
        self.assertEqual((a['median_hot_first_fix_s'], a['median_ordinary_first_fix_s']), (16, 23))
        self.assertEqual((b['hot_starts'], b['hot_fallbacks'], b['median_hot_first_fix_s']), (0, 0, None))
        legacy = row(21, 0, flags=1) + event(0, 1, 0, 0)
        self.assertNotIn('hot_starts', report(legacy)['sessions'][0])

    def test_pre_restore_gauge_and_pin_state(self):
        data = row(13, 100000, flags=2, x_m=-4, y_m=0, measured_dmps=1491, age_ms=98765)
        data += row(13, 120000, x_m=-122, y_m=0x4001)
        data += row(13, 140000, y_m=-1)
        a, b, c = report(data)['boot_sleeps']
        self.assertEqual((a['gap_s'], a['before_restore_mA'], a['remaining_mAh']), (98.77, -4, 1491))
        self.assertEqual((a['gps_enable'], a['panel_good']), (False, False))
        self.assertEqual((b['gps_enable'], b['panel_good']), (True, True))
        self.assertIsNone(c['gps_enable']); self.assertIsNone(c['before_restore_mA'])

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
