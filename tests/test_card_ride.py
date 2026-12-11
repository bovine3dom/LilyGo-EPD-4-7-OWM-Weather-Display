# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from test_flight_report import row
from card_ride import BREAK, collect, merge
from decode_flight import slots


class CardRide(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.folder = self.root / 'C3668AAD'
        self.folder.mkdir()
        self.a, self.b, self.c, self.d = (row(1, t) for t in (10, 20, 30, 40))

    def file(self, name, data):
        (self.folder / name).write_bytes(data)

    def test_numeric_segments_and_torn_tail(self):
        self.file('00000002.RID', self.c + self.d[:37])
        self.file('00000001.RID', self.a + self.b)
        self.file('photo.jpg', b'private')
        data, stats = collect([self.folder])
        self.assertEqual(data, self.a + self.b + self.c + BREAK)
        self.assertEqual([r.ms if r else None for r in slots(data)], [10, 20, 30, None])
        self.assertEqual((stats['files'], stats['damaged_slots'], stats['card_slots']), (2, 1, 4))

    def test_crc_damage_missing_segment_and_boundaries(self):
        self.file('00000001.RID', self.a)
        self.file('00000003.RID', self.b[:-1] + bytes([self.b[-1] ^ 16]) + self.c)
        extra = self.root / '01010101'; extra.mkdir()
        (extra / '00000001.RID').write_bytes(self.d)
        data, stats = collect([self.folder, extra])
        self.assertEqual(data, self.a + BREAK * 2 + self.c + BREAK + self.d)
        self.assertEqual((stats['missing_segments'], stats['damaged_slots'], stats['session_breaks']), (1, 1, 1))
        with self.assertRaisesRegex(ValueError, 'duplicate session'):
            collect([extra, extra])

    def test_internal_fallback_gaps_and_other_boots(self):
        self.file('00000001.RID', self.a + self.b + self.d)
        flash = self.root / 'usb.ride'
        flash.write_bytes(row(3, 10, boot=41) + self.a + self.b + self.c + self.d + row(3, 10, boot=43))
        data, stats = collect([self.folder], flash)
        self.assertEqual(data, self.a + self.b + self.c + self.d)
        self.assertEqual((stats['flash_slots'], stats['output_slots']), (4, 4))
        self.assertEqual(merge([self.a, self.b], [self.c, self.d]), [self.a, self.b, self.c, self.d])
        self.assertEqual(merge([self.c, self.d], [self.a, self.b]), [self.a, self.b, self.c, self.d])
        # Two reports received in one millisecond must keep their recorded order.
        with self.assertRaisesRegex(ValueError, 'ambiguous gap'):
            merge([self.a, row(2, 20), self.d], [self.a, self.b, self.d])
        with self.assertRaisesRegex(ValueError, 'damaged overlapping gap'):
            merge([self.a, BREAK, self.d], [self.a, self.b, self.d])
        repeated = [self.a, self.b, self.b, self.c]
        self.assertEqual(merge(repeated, repeated[:3]), repeated)
        with self.assertRaises(ValueError):
            merge([self.a, self.b, self.c], [self.c, self.b, self.a])

    def test_fallback_between_card_sessions(self):
        self.file('00000001.RID', self.a)
        extra = self.root / '01010101'; extra.mkdir()
        (extra / '00000001.RID').write_bytes(self.d)
        flash = self.root / 'usb.ride'; flash.write_bytes(self.a + self.b + self.c + self.d)
        data, stats = collect([self.folder, extra], flash)
        self.assertEqual((data, stats['session_breaks']), (self.a + self.b + self.c + self.d, 0))
        flash.write_bytes(row(3, 10, boot=41))  # This boot has no mirror in the supplied export.
        data, stats = collect([self.folder, extra], flash)
        self.assertEqual((data, stats['session_breaks']), (self.a + BREAK + self.d, 1))
        with self.assertRaisesRegex(ValueError, 'recording order'):
            collect([extra, self.folder])

    def test_disjoint_intervals_across_millisecond_wrap(self):
        before, after = row(2, 0xffffffff - 20), row(2, 40)
        self.assertEqual(merge([after], [before]), [before, after])

    def test_reject_mixed_boot_and_invalid_segment_numbers(self):
        self.file('00000001.RID', self.a + row(2, 500, boot=50))
        with self.assertRaisesRegex(ValueError, 'one badge boot'):
            collect([self.folder])
        self.file('00000000.RID', self.a)
        with self.assertRaisesRegex(ValueError, 'segment number'):
            collect([self.folder])

    def test_private_cli_output_and_no_overwrite(self):
        out = self.root / 'private.ride'
        self.file('00000001.RID', self.a)
        script = Path(__file__).resolve().parents[1] / 'tools/ridebook/card_ride.py'
        cmd = [sys.executable, str(script), str(out), str(self.folder)]
        subprocess.run(cmd, check=True, capture_output=True)
        self.assertEqual(out.stat().st_mode & 0o777, 0o600)
        self.file('00000001.RID', self.b)
        self.assertNotEqual(subprocess.run(cmd, capture_output=True).returncode, 0)
        self.assertEqual(out.read_bytes(), self.a)


if __name__ == '__main__':
    unittest.main()
