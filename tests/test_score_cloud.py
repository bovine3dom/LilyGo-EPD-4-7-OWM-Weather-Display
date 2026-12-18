# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import subprocess
import tempfile
import unittest
import zlib

from test_phone_gnss import START, STOP, block, slot
from decode_flight import ROW, slots
from phone_forecast import read_fixes
from score_cloud import compare, unpack, summarize

T = 1797000000
MS = T * 1000 + 350


def changed(row, **values):
    body = ROW.pack(*row._replace(**values))[:-4]
    return body + zlib.crc32(body).to_bytes(4, 'little')


class CloudTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'fixture'
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O2',
                            '-I', Path(__file__).with_name('atlas_fake'), '-I', Path(__file__).with_name('h752_fake'),
                            Path(__file__).with_name('test_flight_forecast.cpp'), '-o', exe], check=True)
            cls.data = subprocess.check_output([exe])
        cls.head, cls.points = slots(cls.data)
        cls.fix = dict(type='fix', bootNs=1234, elapsedNs=1234, utcMs=MS, lat=47.1, lon=9,
                       mock=False, accuracyM=300)

    def test_badge_to_reference(self):
        data = self.data + changed(self.head, flags=self.head.flags | 2, utc=T+15) + changed(self.points, utc=T+15)
        report, pairs = compare(data, {MS: self.fix, MS+15001: self.fix})
        self.assertEqual(report['records'], dict(headers=2, partial=1, complete=1))
        self.assertEqual(len(summarize(pairs)), 2)
        r = pairs[0]
        self.assertEqual((r['utc_ms'], r['marker_error_m'], r['since_fix_ms']), (MS, 0, 130000))
        self.assertEqual(r['raw_m'], 6.25)  # 25% on a second railway, 100 m away
        self.assertGreater(r['energy_m'], 6.25)
        self.assertEqual([x['weight'] for x in r['routes']], [.75, .25])
        self.assertEqual([x['run'] for x in r['routes']], [71234, 91234])
        self.assertEqual([x['table'] for x in r['routes']], [0, 1])
        self.assertTrue(r['routes'][0]['marker'])
        self.assertEqual(pairs[1]['offset_ms'], 1)

    def test_detour_keeps_service(self):
        head = changed(self.head, line=1, course_deg=1, sigma_m=2)
        report, pairs = compare(head + self.data[80:], {MS: self.fix})
        self.assertEqual(report['records']['complete'], 1)
        routes = pairs[0]['routes']
        self.assertEqual([x['run'] for x in routes], [71234, 71234])
        self.assertEqual([x['local_rail'] for x in routes], [False, True])
        self.assertTrue(routes[1]['marker'])
        self.assertEqual(routes[1]['weight'], .25)
        legacy = changed(self.head, line=1)
        self.assertEqual(compare(legacy + self.data[80:], {})[0]['records']['damaged'], 1)

    def test_shared_and_breaks(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'session.jsonl.gz'
            for event in [dict(type='assistHistory', bootNs=1400, id=1, fixNs=1234, utcMs=MS),
                          dict(type='assistRequest', bootNs=1100, id=2, kind=2, rawLink=True)]:
                path.write_bytes(block(START, self.fix, event, STOP))
                fixes = read_fixes([path], (), float('inf'))
                self.assertEqual(compare(self.data, fixes)[0]['records']['shared'], 1)
        for reply in [slot(15, 19, utc=T, flags=11, measured_chain_or_unused_m=350),
                      slot(15, 1, utc=T, flags=64, receiver_tod_ms=350)]:
            self.assertEqual(compare(self.data + reply, {MS: self.fix})[0]['records']['shared'], 1)
        self.assertEqual(compare(self.data, {MS: self.fix}, [(MS, MS+1)])[0]['records']['excluded'], 1)
        self.assertEqual(compare(self.data, {MS+751: self.fix})[0]['records']['no_reference'], 1)
        self.assertEqual(compare(self.data, {MS+500: self.fix}, [(MS+1, MS+200)])[0]['records']['no_reference'], 1)

    def test_incomplete_group(self):
        for part in [b'', bytes(80), changed(self.points, boot=2), changed(self.points, ms=987),
                     changed(self.points, sigma_m=1), changed(self.points, listed=3),
                     changed(self.points, line=2), changed(self.points, station=0)]:
            data = self.data[:80] + part
            self.assertIsNone(unpack(data, 0, self.head))
            self.assertEqual(compare(data, {})[0]['records']['damaged'], 1)
        empty = changed(self.head, flags=16, run=0, systems=0, x_m=-(1 << 31), y_m=-(1 << 31), line=0)
        self.assertEqual(compare(empty, {})[0]['records']['no_marker'], 1)


if __name__ == '__main__':
    unittest.main()
