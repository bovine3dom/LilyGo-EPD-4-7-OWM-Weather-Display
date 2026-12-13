#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the range protocol with a tiny in-memory Transitous import."""
from io import BytesIO
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
import transitous_bins as tc


class Snapshot(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.data = {name: name.encode() for name in (
            'tt.bin', 'shape_trip_offsets.bin', 'shape_offsets_idx.bin',
            'shape_offsets_data.bin', 'shapes_idx.bin', 'shapes_data.bin')}
        self.gets = []
        self.changed = self.older = self.swapped = False
        for mock in (patch.object(tc, 'request', self.request), patch.object(tc, 'CHUNK', 7),
                     patch.object(tc.shutil, 'disk_usage', return_value=type('Disk', (), dict(free=20<<30)))):
            mock.start()
            self.addCleanup(mock.stop)

    def request(self, name, headers, method):
        data = self.data[name]
        etag = '"changed"' if self.changed else '"initial"'
        day = '12' if self.older and name == 'shapes_idx.bin' else '13'
        h = {'Last-Modified': f'Sun, {day} Dec 2026 18:08:00 GMT', 'ETag': etag}
        if method == 'GET':
            self.assertEqual(headers['If-Match'], etag)
            lo, hi = map(int, headers['Range'].removeprefix('bytes=').split('-'))
            self.gets.append((name, lo))
            h['Content-Range'] = f'bytes {lo}-{hi}/{len(data)}'
            if self.swapped:
                h['ETag'] = '"other"'
            data = data[lo:hi+1]
        else:
            self.assertEqual(method, 'HEAD')
        reply = BytesIO(data)
        reply.headers = dict(h, **{'Content-Length': str(len(data))})
        reply.status = 206 if method == 'GET' else 200
        return reply

    def test_resume_and_recheck(self):
        self.swapped = True
        with self.assertRaises(ValueError):
            tc.stage(self.root)
        self.assertFalse((self.root/'SHA256SUMS').exists())
        self.swapped = False
        self.gets.clear()
        (self.root/'tt.bin.part').write_bytes(b'tt.')
        tc.stage(self.root)
        self.assertEqual(self.gets[0], ('tt.bin', 3))
        for name, data in self.data.items():
            self.assertEqual((self.root/name).read_bytes(), data)
        self.assertEqual(len((self.root/'SHA256SUMS').read_text().splitlines()), 6)
        self.gets.clear()
        tc.stage(self.root)
        self.assertFalse(self.gets)
        (self.root/'tt.bin').write_bytes(b'broken')
        with self.assertRaisesRegex(ValueError, 'checksum'):
            tc.stage(self.root)
        self.changed = True
        with self.assertRaisesRegex(ValueError, 'new directory'):
            tc.stage(self.root)
        self.assertFalse(self.gets)

    def test_stale_index(self):
        self.older = True
        with self.assertRaisesRegex(ValueError, 'complete timetable'):
            tc.stage(self.root)
        self.assertFalse(self.gets)


if __name__ == '__main__':
    unittest.main()
