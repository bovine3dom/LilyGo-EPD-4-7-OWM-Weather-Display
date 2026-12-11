# SPDX-License-Identifier: GPL-3.0-only
from collections import Counter
from contextlib import redirect_stdout
import csv
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZIP_DEFLATED, ZIP_STORED, BadZipFile, ZipFile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'tools/ridebook'))
from planet_rail import Ids, Routes, build
from planet_links import build as link_pack, links, source
from nearby_extract import box_e5, extract
from rail_modes import policy, source_policy
from rail_verify import verify as verify_files

ED = '12ab' * 16


def write(root, name, cols, rows):
    with (root/name).open('w', encoding='utf8', newline='') as f:
        w = csv.writer(f)
        w.writerow(cols.split())
        w.writerows(rows)


def records(root, name):
    with (root/name).open(encoding='utf-8-sig', newline='') as f:
        return list(csv.DictReader(f))


def feed(root):
    root.mkdir()
    write(root, 'agency.txt', 'agency_id agency_name agency_url agency_timezone',
          [(1, 'Rail, SA', 'https://r.test', 'Etc/UTC'), (2, 'Road', 'https://b.test', 'UTC')])
    codes = [2, 116, 105, 107, 109, 110, 104, 112, 115, 714, 3, 0, 1, 405, 7, 1400, 6, 8, 9999]
    write(root, 'routes.txt', 'route_id agency_id route_short_name route_type',
          [(i+1, 2 if 5 <= i <= 10 else 1, 'Rail' if i >= 5 else 'RE', code) for i, code in enumerate(codes)])
    trips = []
    calls = []
    def add(tid, route, stops, sid=42, shape='', hour=23):
        trips.append((route, sid, tid, 'Nice, via "A"', '0123', 0, 1, 0,
                      tid.split('_')[0] if '_' in tid else '', shape))
        for i, stop in enumerate(stops):
            clock = f'{hour+i:02}:02:00'
            calls.append((tid, clock, clock, stop, i, 'Via "M", côte', int(i==1), int(i==1), 0.125*i if shape else ''))
    add('2', 11, [19, 20], 9, 'road')
    add('9', 3, [0, 2, 3], 8, 'shared')
    # A rail–bus–rail transport shares its block and bounds. Filtering the bus leaves a gap in its offsets.
    add('10_0', 1, [1, 2, 3], shape='main')
    add('10_2', 10, [3, 19, 4], 42, 'road', 25)
    add('10_4', 2, [4, 5], 42, 'mountain', 27)
    # A real through service links its unmodified section offsets.
    add('20_0', 1, [1, 2, 3], shape='shared')
    add('20_2', 4, [3, 4], 42, 'shared', 25)
    add('30', 5, [3, 5], shape='')
    for i, code in enumerate(codes[5:], 6):
        add(str(100+i), i, [19, 20], 9, 'road')
    write(root, 'trips.txt', 'route_id service_id trip_id trip_headsign trip_short_name wheelchair_accessible bikes_allowed cars_allowed block_id shape_id', trips)
    write(root, 'stop_times.txt', 'trip_id arrival_time departure_time stop_id stop_sequence stop_headsign pickup_type drop_off_type shape_dist_traveled', calls)
    write(root, 'shapes.txt', 'shape_id shape_pt_lat shape_pt_lon shape_pt_sequence shape_dist_traveled',
          [(s, f'{46+i*.01:.2f}', 7.2, i, i*10) for s in ('road','main','mountain','shared','unused') for i in range(35)])
    write(root, 'stops.txt', 'stop_id original_stop_id stop_name stop_lat stop_lon location_type parent_station',
          [(x, 's'+str(x), 'Côte, "Gare"', 46.5, 7.2, t, p) for x,t,p in
           [('1_station',1,''),(50,1,''),(0,0,''),(1,0,'1_station'),(2,0,'1_station'),(3,0,''),(4,0,50),(5,0,''),(19,0,''),(20,0,''),(21,0,'1_station')]])
    write(root, 'calendar.txt', 'service_id monday tuesday wednesday thursday friday saturday sunday start_date end_date',
          [(i,1,1,1,1,1,0,0,20261201,20261231) for i in (9,42)])
    write(root, 'calendar_dates.txt', 'service_id date exception_type', [(42,20261225,2),(8,20261224,1),(9,20261226,1)])
    write(root, 'feed_info.txt', 'feed_publisher_name feed_publisher_url feed_lang', [('Test','https://r.test','de')])
    write(root, 'attributions.txt', 'attribution_id route_id organization_name is_producer',
          [('osm','','Map source',1),('a',1,'Passenger rail',1),('b',10,'Replacement bus',1)])
    write(root, 'transfers.txt', 'from_stop_id to_stop_id transfer_type', [(1,19,0)])


def zipfeed(src, dst, compression):
    with ZipFile(dst, 'w', compression=compression) as z:
        for f in sorted(src.iterdir()):
            with z.open(f.name, 'w', force_zip64=True) as out:
                out.write(f.read_bytes())


class PlanetRail(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.src = self.root/'src'
        feed(self.src)

    def verify(self, dst, shaped, extra):
        # Oracle uses the ordinary CSV reader and explicit source IDs. It does not use filter predicates.
        allowed = {str(n) for n in range(1,6)}
        if extra:
            allowed.update(map(str, (12,13,14,15,16))) # tram, subway, monorail, funicular
        trips = [r for r in records(self.src,'trips.txt') if r['route_id'] in allowed]
        tids = {r['trip_id'] for r in trips}
        calls = [r for r in records(self.src,'stop_times.txt') if r['trip_id'] in tids]
        shapes = {r['shape_id'] for r in trips}
        if shaped:
            self.assertEqual(records(dst,'shapes.txt'), [r for r in records(self.src,'shapes.txt') if r['shape_id'] in shapes])
        else:
            self.assertFalse((dst/'shapes.txt').exists())
            for r in trips: del r['shape_id']
            for r in calls: del r['shape_dist_traveled']
        self.assertEqual(records(dst,'trips.txt'),trips)
        self.assertEqual(records(dst,'stop_times.txt'),calls)
        p = {r['stop_id'] for r in calls}
        stops = records(self.src,'stops.txt')
        p |= {r['parent_station'] for r in stops if r['stop_id'] in p}
        self.assertEqual(records(dst,'stops.txt'),[r for r in stops if r['stop_id'] in p])
        self.assertEqual({r['route_id'] for r in records(dst,'routes.txt')},allowed)
        self.assertEqual({r['agency_id'] for r in records(dst,'agency.txt')},{'1'})
        self.assertEqual([r['attribution_id'] for r in records(dst,'attributions.txt')],['osm','a'])
        self.assertFalse((dst/'transfers.txt').exists())
        services = {r['service_id'] for r in trips}
        for name in ('calendar.txt','calendar_dates.txt'):
            self.assertEqual(records(dst,name),[r for r in records(self.src,name) if r['service_id'] in services])
        with source(dst) as table:
            verified = list(links(table,Counter()))
        self.assertEqual([x[:3] for x in verified],[(20,0,2)])

    def test_seek_forward_zip_and_shapes(self):
        zpath = self.root/'planet.gtfs'
        zipfeed(self.src,zpath,ZIP_DEFLATED)
        # Force groups across blocks (including large non-rail prefixes and suffixes).
        with patch('planet_rail.BLOCK', 41):
            for shaped, extra in ((False,False),(True,False),(True,True)):
                manifests=[]
                for name,src,forward in (('dir',self.src,False),('stream',self.src,True),('zip',zpath,False)):
                    dst=self.root/f'{name}-{shaped}-{extra}'
                    r=build(src,dst,ED,('urban','funicular') if extra else (),shaped,forward)
                    self.verify(dst,shaped,extra)
                    manifests.append((dst/'rail-manifest.json').read_bytes())
                    if r['access']=='forward':
                        self.assertEqual(r['range_seeks'],0);self.assertGreater(r['forward_skipped_bytes'],0)
                self.assertEqual(manifests,[manifests[0]]*3)

    def test_sparse_32_bit_ids(self):
        high=2**32-2
        bits=Ids();modes=Routes()
        for n in (1,high):bits.add(n);modes.add(n,109)
        self.assertEqual((bits.n,len(bits.pages),len(modes.pages)),(2,2,2))
        self.assertFalse(bits.add(high));self.assertEqual(modes.get(high),109)
        def addrow(name,row):
            with (self.src/name).open('a',newline='') as f:csv.writer(f).writerow(row)
        addrow('routes.txt',(high,1,'Late sleeper',105))
        addrow('calendar_dates.txt',(high,20261225,1))
        addrow('stops.txt',(high,'x','High index',46.51,7.2,0,'1_station'))
        addrow('trips.txt',(high,high,high,'End','0500',0,1,0,'',''))
        for n,stop in enumerate((high,1)):
            addrow('stop_times.txt',(high,f'49:0{2*n}:00',f'49:0{2*n+1}:00',stop,n,'End',0,0,''))
        dst=self.root/'sparse';report=build(self.src,dst,ED)
        self.assertEqual(report['counts']['service_ids'],3)
        self.assertEqual(records(dst,'trips.txt')[-1]['trip_id'],str(high))
        self.assertEqual(records(dst,'stop_times.txt')[-2]['stop_id'],str(high))
        self.assertEqual(records(dst,'calendar_dates.txt')[-1]['service_id'],str(high))

    def test_missing_references_publish_nothing(self):
        for name,remove in [('stop_times.txt',b'9,'),('stops.txt',b'1_station,'),('agency.txt',b'1,'),
                            ('calendar_dates.txt',b'8,'),('shapes.txt',b'mountain,')]:
            p=self.src/name;old=p.read_bytes()
            p.write_bytes(b''.join(r for r in old.splitlines(keepends=True) if not r.startswith(remove)))
            with self.assertRaises(ValueError):build(self.src,self.root/'out',ED,shapes=True)
            self.assertFalse((self.root/'out').exists())
            self.assertFalse(list(self.root.glob('.planet-rail-*')))
            p.write_bytes(old)

    def test_verify_saved_subset(self):
        dst=self.root/'saved';build(self.src,dst,ED)
        verified=verify_files(dst,ED);self.assertEqual(verified['verified_tables'],9)
        z=self.root/'saved.zip';zipfeed(dst,z,ZIP_DEFLATED)
        self.assertEqual(verify_files(z,ED,verified['rail_manifest_sha256']),verified)
        with self.assertRaisesRegex(ValueError,'manifest'):verify_files(dst,ED,'0'*64)
        extra=dst/'optional.txt';extra.write_text('column\n')
        with self.assertRaisesRegex(ValueError,'names'):verify_files(dst,ED)
        extra.unlink();p=dst/'stop_times.txt';p.write_bytes(p.read_bytes().replace(b'23:02:00',b'23:03:00',1))
        with self.assertRaisesRegex(ValueError,'SHA-256'):verify_files(dst,ED)

    def test_middle_shape_vertex_is_checked(self):
        p=self.src/'shapes.txt'
        rows=records(self.src,'shapes.txt')
        next(r for r in rows if r['shape_id']=='shared' and r['shape_pt_sequence']=='10')['shape_pt_sequence']='9'
        write(self.src,p.name,' '.join(rows[0]),[list(r.values()) for r in rows])
        with self.assertRaisesRegex(ValueError,'geometry'):build(self.src,self.root/'out',ED,shapes=True)
        self.assertFalse((self.root/'out').exists())

    def test_corrupt_zip_tail_and_existing_output(self):
        path=self.root/'planet.zip';zipfeed(self.src,path,ZIP_STORED)
        with ZipFile(path) as z:
            tail=z.getinfo('stop_times.txt')
        with path.open('r+b') as f:
            f.seek(tail.header_offset+26);name,extra=struct.unpack('<HH',f.read(4))
            f.seek(tail.header_offset+30+name+extra+tail.file_size-8);f.write(b'X')
        with self.assertRaises(BadZipFile):build(path,self.root/'out',ED)
        self.assertFalse((self.root/'out').exists())
        build(self.src,self.root/'out',ED)
        with self.assertRaises(ValueError):build(self.src,self.root/'out',ED,shapes=True)
        self.verify(self.root/'out',False,False)

    def test_downstream_profile_and_edition(self):
        rail = self.root/'rail'; rich = self.root/'rich'
        build(self.src,rail,ED)
        build(self.src,rich,ED,('urban','funicular'))
        self.assertEqual(source_policy(rich,ED),policy(('urban','funicular')))
        self.assertEqual(source_policy(rich,ED,()),policy())
        box = box_e5((7.1,46.4,7.3,46.6))
        def extract_count(src,name,also=None):
            dst=self.root/name
            with redirect_stdout(io.StringIO()):extract(src,dst,box,ED,also)
            return json.loads((dst/'region.json').read_text())['runs']
        baseline=extract_count(rail,'base-region')
        self.assertEqual(extract_count(rich,'limited-region',()),baseline)
        self.assertGreater(extract_count(rich,'full-region'),baseline)
        with self.assertRaisesRegex(ValueError,'absent'):extract_count(rail,'wrong',['urban'])
        with self.assertRaisesRegex(ValueError,'edition'):extract(rail,self.root/'wrong',box,'21'*32)
        packed=self.root/'subset.zip';zipfeed(rich,packed,ZIP_DEFLATED)
        self.assertEqual(source_policy(packed,ED),source_policy(rich,ED))
        with self.assertRaisesRegex(ValueError,'edition'):link_pack(packed,self.root/'wrong.blk',bytes(32))
        with self.assertRaisesRegex(ValueError,'absent'):build(rail,self.root/'bad',ED,('funicular',))
        with self.assertRaisesRegex(ValueError,'shaped'):build(rail,self.root/'bad',ED,shapes=True)

    def test_source_contract(self):
        with self.assertRaises(ValueError):build(self.src,self.src/'out',ED)
        with self.assertRaises(ValueError):build(self.src,self.root/'out','invalid')
        (self.src/'frequencies.txt').write_text('trip_id,start_time,end_time,headway_secs\n')
        with self.assertRaisesRegex(ValueError,'expanded'):build(self.src,self.root/'out',ED)


if __name__ == '__main__':
    unittest.main()
