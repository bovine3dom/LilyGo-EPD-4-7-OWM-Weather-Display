# SPDX-License-Identifier: GPL-3.0-only
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from test_flight_report import row
from test_acquisition import BOOT, UTC, sample, rf
from ride_brief import brief, bundle, channel_report, latest, select_boot
from test_raw_gnss import chunks, rxm


def marker(boot, x=12345):
    return row(3,0,boot=boot,x_m=x,y_m=-54321)


def image():
    app = bytearray(208)
    app[0] = 0xe9
    app[32:36] = bytes.fromhex('3254cdab')
    struct.pack_into('<ii',app,176,12345,-54321)
    return app


class Brief(unittest.TestCase):
    def test_measurements_are_separate_from_channel_flags(self):
        blob = sample(0)
        self.assertEqual(channel_report(blob)['numeric_gps_ranges'], 0)
        packets = [rxm(True), rxm(True, (1, 1, 3)), rxm(True, pr=float('nan')), rxm(True, (1, 55))]
        for i, raw in enumerate(packets):
            blob += chunks('ranges',raw,ms=2000+i*1000,tag=i+1)[:-80]
        result = channel_report(blob)
        self.assertEqual(result['raw_range_frames'], 4)
        self.assertEqual(result['numeric_gps_ranges'], 4)
        self.assertEqual(result['two_numeric_gps_frames'], 1)
        self.assertEqual(result['geometry_frames'], 0)
        self.assertEqual(result['residuals']['gps:held']['flagged_channels'], 1)

    def test_stationary_window_keeps_outliers_but_excludes_morning(self):
        start = 10800
        blob = marker(BOOT)+rf(start*1000)+sample(start*1000+100)
        blob += row(1, start*1000+900, boot=BOOT, x_m=1234, y_m=-300, measured_dmps=91)
        blob += rf(start*1000+10000)+row(14,start*1000+15000,boot=BOOT,systems=1)
        blob += row(1,25200000,boot=BOOT,measured_dmps=445)+sample(25200000)
        result = channel_report(blob,still=(start,25200))
        self.assertEqual(result['requested_s'], 14400)
        self.assertEqual(result['stationary']['speed_mps']['maximum'], 9.1)
        self.assertEqual(result['stationary']['observed_s'], 10)
        self.assertEqual(result['receiver_coverage_pct'], 0.07)
        self.assertEqual(result['battery_windows'], 1)
        self.assertEqual(result['residuals']['gps:held']['reports'], 1)
        with self.assertRaises(ValueError):
            channel_report(blob+row(2,start*1000,boot=123456),still=(start,25200))

    def test_boot_selection_uses_the_known_evening_start(self):
        boot = 0xffeeddcc
        night = marker(boot)+bytes(80)+row(2, 20000, boot=boot)
        data = marker(123)+night+marker(456)
        self.assertEqual(select_boot(data,boot),night)
        with self.assertRaises(ValueError):
            select_boot(data,321)
        with self.assertRaises(ValueError):
            select_boot(data+night,boot)

    def test_select_latest_build(self):
        blob = marker(5,78)+row(1,700,boot=5)+marker(6)+row(1,800,boot=6)+marker(7)
        self.assertEqual(latest(blob,image()),2)
        r = brief(blob,2)
        self.assertEqual((r['segments'],r['fixes'],r['first_slot']),(2,1,2))
        with self.assertRaises(ValueError):
            latest(blob+marker(8,9),image())
        with self.assertRaises(ValueError):
            latest(blob+row(1,8,boot=8),image())
        with self.assertRaises(ValueError):
            latest(blob,b'wrong')
        self.assertEqual(latest(blob+row(1,1,boot=8)+marker(9),image()),6)

    def test_many_wakes_and_partial_record(self):
        blob = bytes(80)+b''.join(marker(i)+row(1,1000,boot=i,x_m=1987654321) for i in range(100))
        a = brief(blob)
        self.assertEqual((a['fixes'],len(a['longest']),a['damaged']),(100,6,1))
        self.assertNotIn('1987654321',json.dumps(a))
        self.assertLess(len(json.dumps(a)),8192)
        with self.assertRaises(ValueError):
            brief(bytes(80))

    def test_repeated_stale_clock(self):
        blob = rf(0, utc=UTC) + b''.join(sample(t, offset=-4934) for t in (0, 65000, 130000))
        item, = brief(blob + sample(195000))['longest']
        self.assertFalse(item['clock_candidate'])
        self.assertTrue(item['badge_conflict'])
        self.assertEqual(item['clock_step_s'], 4934)
        self.assertNotIn(str(UTC), json.dumps(item))

    def test_bundle_in_isolated_interpreter(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            script, app, capture = root/'brief.pyz',root/'firmware.bin',root/'ride'
            bundle(script)
            with self.assertRaises(FileExistsError):
                bundle(script)
            app.write_bytes(image())
            blob = marker(BOOT)+rf(1000)+sample(6000)+sample(71000)+sample(136000)
            capture.write_bytes(blob)
            result = subprocess.check_output([sys.executable,'-I','-S',script,capture,'--app',app],cwd=root)
            self.assertEqual(capture.read_bytes(),blob)
            parsed = json.loads(result)
            self.assertEqual(parsed,brief(blob))
            self.assertTrue(parsed['longest'][0]['clock_candidate'])
            self.assertEqual(parsed['solution_states'],{'held':3})
            for mode in (['--channels'], ['--still', '0', '120']):
                compact = subprocess.check_output([sys.executable,'-I','-S',script,capture,*mode],cwd=root)
                self.assertEqual(json.loads(compact),channel_report(blob,still=(0,120) if len(mode)>1 else None))
                self.assertLessEqual(len(compact),8192)
                self.assertNotIn(b'1234567',compact)
            capture.write_bytes(marker(42)+blob+marker(43))
            selected = subprocess.check_output([sys.executable,'-I','-S',script,capture,
                                                '--boot',f'{BOOT:08x}','--still','0','120'],cwd=root)
            self.assertEqual(json.loads(selected),channel_report(blob,still=(0,120)))
            self.assertLessEqual(len(result),8192)
            for key in (b'payload',b'1234567',b'boot_id',b'utc',b'firmware.bin'):
                self.assertNotIn(key,result)


if __name__ == '__main__':
    unittest.main()
