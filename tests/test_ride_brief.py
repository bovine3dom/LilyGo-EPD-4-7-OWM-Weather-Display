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
from ride_brief import brief, bundle, latest


def marker(boot, x=12345):
    return row(3,0,boot=boot,x_m=x,y_m=-54321)


def image():
    app = bytearray(208)
    app[0] = 0xe9
    app[32:36] = bytes.fromhex('3254cdab')
    struct.pack_into('<ii',app,176,12345,-54321)
    return app


class Brief(unittest.TestCase):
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
            self.assertLessEqual(len(result),8192)
            for key in (b'payload',b'1234567',b'boot_id',b'utc',b'firmware.bin'):
                self.assertNotIn(key,result)


if __name__ == '__main__':
    unittest.main()
