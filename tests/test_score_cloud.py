# SPDX-License-Identifier: GPL-3.0-only
from math import exp, log, sqrt
from pathlib import Path
import subprocess
import tempfile
import struct
import unittest
import zlib

from test_phone_gnss import START, STOP, block, slot
from decode_flight import ROW, slots
from phone_forecast import read_fixes
from score_cloud import compare, coverage, radial_rank, unpack, summarize, service_weights
from score_corridor import gaps
from import_journey import make_index, summary, REF, HEADER, SOURCES, SPAN
from export_rides import decode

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
            cls.walk = subprocess.check_output([exe, 'connection'])
            cls.mixed = subprocess.check_output([exe, 'automatic', 'unlisted'])
            cls.wide = subprocess.check_output([exe, 'six', 'clocks', 'area'])
        cls.head, cls.points = slots(cls.data)
        cls.fix = dict(type='fix', bootNs=1234, elapsedNs=1234, utcMs=MS, lat=47.1, lon=9,
                       mock=False, accuracyM=300)

    def test_wide_snapshot(self):
        head = next(slots(self.wide))
        points = unpack(self.wide, 0, head)
        self.assertGreater(len(points), 192)
        report, pairs = compare(self.wide, {MS: self.fix})
        self.assertEqual(report['paired'], 1)
        self.assertGreater(pairs[0]['energy_m'], 0)
        rows = service_weights(head, points)
        self.assertEqual([r['run'] for r in rows], [71234, 91234, 102, 103, 104, 105])
        self.assertEqual([i for i, r in enumerate(rows) if r['marker']], [4])
        for r in rows:
            self.assertAlmostEqual(r['weight'], .15, places=5)
        self.assertIsNone(unpack(self.wide[:-ROW.size], 0, head))
        bad = self.wide[:-ROW.size] + changed(list(slots(self.wide))[-1], flags=1)
        self.assertIsNone(unpack(bad, 0, head))

    def test_history_import_links_the_original_snapshot(self):
        raw = bytearray(64)
        struct.pack_into('<4sHBBIQ', raw, 0, b'TRP1', 64, 0, 0, 14, T)
        struct.pack_into('<I', raw, 60, zlib.crc32(raw[:60]))
        self.assertEqual(summary(['TRP1 '+raw.hex(), 'TRP1 end'], 14), raw)
        stop = changed(self.head, kind=5, flags=0)
        data = stop + self.data + stop + self.data
        index = make_index(raw, 3, [(7, 9, data)], 2, 42)
        self.assertEqual(index[:4], b'RTJ1')
        self.assertEqual(len(index), HEADER+16)
        self.assertEqual(zlib.crc32(index[:HEADER-4]), struct.unpack_from('<I', index, HEADER-4)[0])
        self.assertEqual(decode(index[24:88], {})['sequence'], 3)
        self.assertEqual(REF.unpack_from(index, HEADER), (7, 9, ROW.size, self.head.crc))
        self.assertEqual(SPAN.unpack_from(index, SOURCES+12), (7, 9, ROW.size, 9, ROW.size+len(self.data)))
        fix = changed(self.head, kind=1)
        index = make_index(raw, 3, [(7, 9, fix + self.data), (8, 1, fix + stop + fix)], 1, 42)
        self.assertEqual(struct.unpack_from('<I', index, SOURCES)[0], 2)
        self.assertEqual(SPAN.unpack_from(index, SOURCES+12), (7, 9, 0, 9, ROW.size+len(self.data)))
        self.assertEqual(SPAN.unpack_from(index, SOURCES+12+SPAN.size), (8, 1, 0, 1, ROW.size))
        with self.assertRaises(ValueError):
            make_index(raw, 3, [(7, 9, data)], 3, 42)
        with self.assertRaises(ValueError):
            make_index(raw, 3, [(7, 9, self.data+changed(self.head, kind=5, flags=64))], 1, 42)
        with self.assertRaises(ValueError):
            make_index(raw, 3, [(7, 9, self.data[:-1]+bytes([self.data[-1]^1])+stop)], 1, 42)

    def test_forecast_health(self):
        old, _ = compare(self.data, {})
        self.assertNotIn('queue_samples', old['records'])
        h = changed(self.head, listed=254, quality=-66, signals=0, good_signals=1, sats_used=2, fourth_cn=-1)
        counts, _ = compare(h + self.data[ROW.size:], {})
        self.assertEqual([counts['records'][k] for k in ('headers', 'queue_samples', 'before_write_threshold',
                         'skipped_pressure', 'skipped_unavailable', 'deferred_batches')], [1, 1, 1, 1, 2, 255])

    def test_local_departure_clock(self):
        h = changed(self.head, line=0, date=0x31545044, station=181100,
                    measured_chain_or_unused_m=392345, prior_chain_m=610000)
        report, pairs = compare(h + self.data[ROW.size:], {MS: self.fix})
        self.assertEqual(report['records']['departure_clocks'], 1)
        self.assertEqual(pairs[0]['observed_stand_ms'], 181100)
        self.assertEqual(pairs[0]['clock_depart_120s'], .392345)
        self.assertEqual(pairs[0]['clock_depart_600s'], .61)
        self.assertEqual(pairs[0]['routes'], [])
        self.assertNotIn('observed_stand_ms', compare(self.data, {MS: self.fix})[1][0])

    def test_receiver_disks(self):
        # A point at the centre gives a Rayleigh distance after receiver noise.
        for p in (0, .1, .5, .8, .9, .95, .99999):
            radius = 30*sqrt(-2*log(1-p))
            self.assertAlmostEqual(radial_rank([(4, 7, 1, 0)], 4, 7, radius, 30), p, places=10)
        # At radius = offset = sigma the Rice CDF is (1 - I0(1)/e)/2.
        expected = (1-1.2660658777520084*exp(-1))/2
        for x, y in ((5, 0), (0, -5), (3, 4)):
            self.assertAlmostEqual(radial_rank([(x, y, 1, 0)], 0, 0, 5, 5), expected, places=10)
        split = [(0, 0, .6, 0), (1e5, 0, .4, 1)]
        self.assertAlmostEqual(radial_rank(split, 0, 0, 500, 10), .6)
        self.assertAlmostEqual(radial_rank(split, 0, 0, 1e5, 10), .8, places=4)
        self.assertEqual(coverage([{'radial_rank': (i+.5)/100} for i in range(100)]),
                         {'50': 50., '80': 80., '90': 90., '95': 95.})

    def test_independent_graph_gaps(self):
        fixes = {MS+1000*i: dict(self.fix, speedMps=30, bearingDeg=90, utcMs=MS+i*1000)
                 for i in (0, 30, 120, 300, 600, 601, 631, 721)}
        rows = list(gaps(fixes, [(MS, MS+722000)]))
        self.assertEqual([s for s, _, _ in rows], [30, 120, 300, 600, 30, 120])
        withheld = {f['utcMs'] for _, _, f in rows}
        anchors = {f['utcMs']-int(a[-1]*1000) for _, a, f in rows}
        self.assertEqual(anchors, {MS, MS+601000})
        self.assertFalse(anchors & withheld)
        split = list(gaps(fixes, [(MS, MS+600000), (MS+601000, MS+700000)]))
        self.assertEqual([s for s, _, _ in split], [30, 120, 300, 30])

    def test_connection_excluded_from_rail_score(self):
        head = changed(self.head, flags=4|128, run=0, systems=0, line=-1, sigma_m=1)
        report, pairs = compare(head, {MS: self.fix})
        self.assertEqual(report['records'], dict(headers=1, connection=1))
        self.assertFalse(pairs)

    def test_connection_has_its_own_two_dimensional_score(self):
        head = next(slots(self.walk))
        points = unpack(self.walk, 0, head)
        self.assertEqual(len(points), 144)
        for k in (0, 1):
            self.assertAlmostEqual(sum(p[k]*p[2] for p in points), 0, places=5)
            self.assertAlmostEqual(sum(p[k]**2*p[2] for p in points), 2500, delta=.01)
        self.assertFalse(compare(self.walk, {MS: self.fix})[1])
        report, pairs = compare(self.walk + self.data, {MS: self.fix}, connections=True)
        self.assertEqual(report['records'], dict(headers=2, complete=1, rail=1))
        self.assertEqual(summarize(pairs)[0]['source'], 'connection')
        self.assertFalse(pairs[0]['routes'])
        self.assertIsNone(unpack(self.walk, 0, head._replace(line=1)))
        self.assertIsNone(unpack(self.walk[:-ROW.size], 0, head))

    def test_automatic_area_keeps_unlisted_rail_mass(self):
        head = next(slots(self.mixed))
        points = unpack(self.mixed, 0, head)
        self.assertEqual(len(points), 146)
        area = [(x, y, w/.6) for x, y, w, branch in points if branch == 255]
        for k, centre in enumerate((60, 80)):
            self.assertAlmostEqual(sum(p[k]*p[2] for p in area), centre, places=4)
            self.assertAlmostEqual(sum((p[k]-centre)**2*p[2] for p in area), 2500, delta=.01)
        self.assertIsNone(unpack(self.mixed, 0, head._replace(flags=head.flags | 1)))
        self.assertIsNone(unpack(self.mixed, 0, head._replace(sigma_m=4)))
        report, pairs = compare(self.mixed, {MS: self.fix})
        self.assertEqual(report['paired'], 1)
        row = pairs[0]
        self.assertAlmostEqual(row['area_mass'], .6, places=5)
        planned, unlisted = row['routes']
        self.assertFalse(planned['marker'] or unlisted['marker'])
        self.assertAlmostEqual(planned['weight'], .3)
        self.assertAlmostEqual(unlisted['weight'], .1)
        self.assertTrue(unlisted['unlisted'])
        self.assertIsNone(unlisted['run'])
        self.assertEqual(summarize(pairs)[0]['source'], 'unassigned')

    def test_packed_grids_match_earlier_recordings(self):
        def recording(layout, line, points):
            count = (len(points)+3)//4
            result = changed(self.head, sigma_m=layout, course_deg=255 if line >= 0 else 0,
                             line=line, run=len(points), systems=count)
            for i in range(count):
                group = points[4*i:4*i+4]
                row = bytearray(changed(self.points, sigma_m=i, systems=count, listed=len(group)))
                for j, (x, y, w, branch) in enumerate(group):
                    struct.pack_into('<fff', row, 16+12*j, x, y, w)
                    row[64+j] = branch
                struct.pack_into('<I', row, 76, zlib.crc32(row[:76]))
                result += row
            return unpack(result, 0, next(slots(result)))

        for layout, line, rail_count, side in [(3, -1, 0, 12), (4, 0, 0, 12), (4, 0, 48, 12),
                                                (5, 1, 49, 6), (5, 1, 156, 6), (5, 1, 157, 4), (5, 1, 176, 4)]:
            with self.subTest(layout=layout, rails=rail_count):
                mass, branch = (.4 if rail_count else 1.), (0 if line < 0 else 255)
                rail = [(i, 1, .6/rail_count, int(layout == 5)) for i in range(rail_count)]
                weights = [(i+1)*2/(side*(side+1)) for i in range(side)]
                compact = [(i, -i, p*mass, branch) for i, p in enumerate(weights)]
                full = [(i, -j, p*q*mass, branch) for i, p in enumerate(weights) for j, q in enumerate(weights)]
                old = recording(layout, line, rail+full)
                new = recording(layout+3, line, rail+compact)
                self.assertEqual(len(old), rail_count + side**2)
                for a, b in zip(old, new, strict=True):
                    self.assertEqual((a[0], a[1], a[3]), (b[0], b[1], b[3]))
                    self.assertAlmostEqual(a[2], b[2])
                self.assertIsNone(recording(layout+3, line, rail+compact[:-1]))

    def test_badge_to_reference(self):
        data = self.data + changed(self.head, flags=self.head.flags | 2, utc=T+15, spread_m=32767) + changed(self.points, utc=T+15)
        report, pairs = compare(data, {MS: self.fix, MS+15001: self.fix})
        self.assertEqual(report['records'], dict(headers=2, partial=1, complete=1))
        groups = summarize(pairs)
        self.assertEqual(len(groups), 2)
        self.assertTrue(all(g['coverage_pct']['50'] == 100 for g in groups))
        r = pairs[0]
        self.assertEqual((r['utc_ms'], r['marker_error_m'], r['since_fix_ms']), (MS, 0, 130000))
        self.assertEqual(r['raw_m'], 6.25)  # 25% on a second railway, 100 m away
        self.assertGreater(r['energy_m'], 6.25)
        self.assertEqual([x['weight'] for x in r['routes']], [.75, .25])
        self.assertEqual([x['run'] for x in r['routes']], [71234, 91234])
        self.assertEqual([x['table'] for x in r['routes']], [0, 1])
        self.assertTrue(r['routes'][0]['marker'])
        self.assertEqual(pairs[1]['offset_ms'], 1)
        self.assertEqual([p['omitted_rail_mass'] for p in pairs], [0, .5])
        legacy = changed(self.head, spread_m=65535)
        _, old = compare(legacy + self.data[80:], {MS: self.fix})
        self.assertIsNone(old[0]['omitted_rail_mass'])
        self.assertEqual(len(summarize(old)), 1)

    def test_detour_keeps_service(self):
        head = changed(self.head, line=1, course_deg=1, sigma_m=2)
        report, pairs = compare(head + self.data[80:], {MS: self.fix})
        self.assertEqual(report['records']['complete'], 1)
        routes = pairs[0]['routes']
        self.assertEqual([x['run'] for x in routes], [71234, 71234])
        self.assertEqual([x['local_rail'] for x in routes], [False, True])
        self.assertTrue(routes[1]['marker'])
        self.assertEqual(routes[1]['weight'], .25)
        other = changed(self.head, line=1, course_deg=0, sigma_m=2)
        _, planned = compare(other + self.data[80:], {MS: self.fix})
        groups = summarize(pairs + planned)
        self.assertEqual([(g['local_leads'], g['n']) for g in groups], [(False, 1), (True, 1)])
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
                      slot(15, 26, utc=T, flags=3, measured_chain_or_unused_m=350),
                      slot(15, 27, utc=T, flags=1, measured_chain_or_unused_m=350),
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
