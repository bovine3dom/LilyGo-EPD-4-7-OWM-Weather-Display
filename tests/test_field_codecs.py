#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
import copy
import ctypes.util
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory
import unittest
import zlib

ROOT=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(ROOT/'tools/field_atlas'),str(ROOT/'tools/ridebook')]
from compare_log_codecs import compare
from field_codec_results import report
from plan_sd_reads import measure, sample_indices
from fast_atlas import check_cache, station_grid, keys, motion_hours
from station_order import distances, point, ranked


class FieldCodecs(unittest.TestCase):
    def test_direct_rail_ranks(self):
        # The train turns back after call 2. Call 1 allows alighting only.
        # The last call allows boarding only. A change at call 2 is a new run.
        points = [point(0, x*100000) for x in (1, 2, 4, 3, 10)] + [None]
        calls = [(0, 0), (1, 1), (2, 0), (3, 0), (4, 4), (5, 0)]
        result = distances(points, [calls, [(2, 0), (4, 0)]])
        self.assertEqual(result, [333585, 0, 667170, 0, 0, 0])

    def test_local_alias_ranks(self):
        rows = [(4500000, 100000, b'St John', 90),
                (4500000, 100000, b'Saint-John', 70),
                (4500010, 100000, b'Saint John Hall 1 - 2', 130),
                (4600000, 100000, b'St John', 120)]
        # Keep the canonical spelling and all site IDs. A remote namesake
        # keeps its own rank. The concourse supplies the longest journey.
        self.assertEqual(ranked(rows), [(0, 2), (1, 2), (2, 2), (3, 3)])

    def test_fast_directory(self):
        raw = b'RKB1'+bytes(32)+struct.pack('<HH6H',1,1,1,0,0,0,0,0)+struct.pack('<iiHH',1,2,0,0)+b'Nice\0'
        names = keys(raw)
        grid = station_grid(raw)
        def entry(tag, data):
            return struct.pack('<4s32sI',tag,b'k'*32,len(data))+data
        pack = b'QAT1'+entry(b'KEY2', names)+entry(b'KIX1',grid)
        check_cache(pack)
        check_cache(b'QAT1')
        for bad in (pack[:-1],pack+b'!',pack[:-1]+b'\0',b'QAT1'+entry(b'KIX1',grid),
                    b'QAT1'+entry(b'KEY2',names[:-2]+b'\xff\xff')):
            with self.assertRaises(ValueError):
                check_cache(bad)

    def test_motion_hours(self):
        def fixture(first, last):
            header = bytearray(4096)
            struct.pack_into('<4sHH', header, 0, b'MVI1', 1, 4)
            struct.pack_into('<IIHH', header, 120, 1, 256, 16, 255)
            seed = zlib.crc32(header[:-4])
            struct.pack_into('<I', header, 4092, seed)
            for i, times in enumerate(([first]*255, [last]), 1):
                page = bytearray(4096)
                struct.pack_into('<4sIHH', page, 0, b'MVP1', i, 3, len(times))
                for j, (a, b) in enumerate(times):
                    struct.pack_into('<II', page, 12+j*16, a, b)
                struct.pack_into('<I', page, 4092, zlib.crc32(page[:-4], seed))
                header.extend(page)
            return header
        raw = fixture((5399, 5400), (86399, 86400))
        masks = motion_hours(raw)
        self.assertEqual(struct.unpack_from('<IHH', masks), (256, 3, 0x8001))
        long = motion_hours(fixture((0, 90000), (166000, 172801)))
        self.assertEqual(struct.unpack_from('<IHH', long), (256, 65535, 0xc001))
        def layer(tag, data):
            return struct.pack('<4s32sI', b'MH01', tag*32, len(data))+data
        a, b = layer(b'a', masks), layer(b'b', long)
        check_cache(b'QAT1'+a+b)
        for bad in (a+a, a[:-1], a[:-1]+bytes([a[-1]^1]), layer(b'b', long[2:])):
            with self.assertRaises(ValueError):
                check_cache(b'QAT1'+bad)
        raw[-13] ^= 1
        for bad in (raw, raw[:-1], fixture((1, 1), (2, 4)), fixture((1, 2), (3, 14*86400))):
            with self.assertRaises(ValueError):
                motion_hours(bad)

    def test_page_read_plan(self):
        self.assertEqual(sample_indices(100,4),[12,37,62,87]);self.assertEqual(sample_indices(2,128),[0,1])
        with self.assertRaises(ValueError):sample_indices(0,128)
        class FixtureEncoder:
            def encode(self,stream):
                raw=zlib.decompress(stream)
                # Cover sector boundaries and a compressed page larger than its input.
                a,b=(512,513) if raw[0]==1 else (513,4100)
                return raw,[stream,bytes(a),b'',bytes(1024),bytes(b)]
        with TemporaryDirectory() as tmp:
            p=Path(tmp)/'pages';p.write_bytes(bytes([1])*4096+bytes([2])*4096);r=measure(p,128,FixtureEncoder())
            self.assertEqual(r['totals']['raw']['sectors'],16);self.assertEqual(r['totals']['libdeflate12']['sectors'],3)
            self.assertEqual(r['totals']['lz4hc12']['sectors'],10);self.assertEqual(r['lz4_fewer_sectors_than_raw'],1)
            self.assertEqual(r['totals']['zstd19']['sectors'],4)
            p.write_bytes(b'partial')
            with self.assertRaises(ValueError):measure(p,128,FixtureEncoder())

    def test_device_report(self):
        samples=[dict(group='relief',index=3,raw=100,spans=[[i*30,30+i] for i in range(5)])]
        start='CODECBENCH begin cpu_mhz=240 zstd_context_psram=95000 output_psram=100 trials=21 cookie=1234 largest_psram=123 scratch=zone-loan'
        times=[f'CODECTIME case=0 tile=3 raw=100 codec={i} bytes={30+i} first_us=33 median_us=28 p95_us=30' for i in range(5)]
        end='CODECBENCH done checked=110';rows=[start,*times,end]
        d=report(rows,samples);self.assertEqual(d['checked_decodes'],110);self.assertEqual(d['groups']['relief']['codecs']['zstd3']['median_us'],28)
        for bad in (rows[:-1],rows[1:],rows+[end],[start,*times[:-1],end],[start,times[0],*times,end],['CODECBENCH allocation-failed'],[start,*times,'CODECBENCH done checked=109']):
            with self.assertRaises(ValueError):report(bad,samples)
        other=copy.deepcopy(samples);other[0]['spans'][1][1]+=1
        with self.assertRaises(ValueError):report(rows,other)

    @unittest.skipUnless(all(ctypes.util.find_library(x) for x in ('zstd','lz4')),'host codec libraries')
    def test_log_report(self):
        rows=[]
        for i in range(17):
            b=bytearray(76);struct.pack_into('<III',b,0,0x31474c52,100,i*1000);rows.append(b+struct.pack('<I',zlib.crc32(b)))
        data=b''.join(rows);d=compare(data);self.assertEqual(d['records'],17);self.assertEqual(d['current_bytes'],1360)
        self.assertEqual(d['rows_per_block']['8']['blocks'],3);self.assertEqual(d['rows_per_block']['32']['blocks'],1)
        for r in d['rows_per_block'].values():self.assertTrue(all(v%4==0 and v<=1360+r['blocks']*12 for k,v in r.items() if k!='blocks'))
        for bad in (data[:-1],data[:80]+b'\xff'*80,data[:-1]+bytes([data[-1]^255])):
            with self.assertRaises(ValueError):compare(bad)


if __name__=='__main__':unittest.main()
