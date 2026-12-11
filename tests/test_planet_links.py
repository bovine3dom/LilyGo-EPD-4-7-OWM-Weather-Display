# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import csv
import hashlib
import io
import struct
import sys
import tempfile
import unittest
from zipfile import ZipFile
from zlib import crc32
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from planet_links import build,write,DATA,LINK,PAGE,PER,HEAD
from planet_link_budget import budget, count_calls

ED=hashlib.sha256(b'fixture release').digest()
def make(d):
    def table(name,head,rows):
        with (d/(name+'.txt')).open('w',newline='') as f:
            w=csv.writer(f);w.writerow(head.split());w.writerows(rows)
    table('routes','route_id route_type',[('regional',106),('express',2),('bus',3),('replacement',110),('lorry',112)])
    trips=[];calls=[]
    def add(vid,offset,stops,dep='24:57:00',kind='regional',calendar=19,block=None):
        k=f'{vid}_{offset}';trips.append((kind,calendar,k,'New public number',block if block is not None else vid))
        for i,station in enumerate(stops,0):
            calls.append((k,dep,dep,station,i,'City, centre'))
    add(1,0,[80,81,82]);add(1,2,[82,86],'25:04:00','express');add(1,3,[86,87],'25:15:00')
    add(2,0,[20,21]);add(2,1,[22,23])                    # station mismatch
    add(3,0,[20,21]);add(3,1,[21,23],calendar=8)           # calendar mismatch
    add(4,0,[20,21]);add(4,1,[21,23],'24:55:00')          # clock runs backwards
    add(5,0,[20,21]);add(5,1,[21,22],kind='replacement');add(5,2,[22,23])
    add(6,0,[30,31]);add(6,8,[31,32]);add(7,0,[32,33],block=6)
    table('trips','route_id service_id trip_id trip_short_name block_id',trips)
    table('stop_times','trip_id arrival_time departure_time stop_id stop_sequence stop_headsign',calls)
class Pages(unittest.TestCase):
    def test_connections(self):
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp);make(d);out=d/'links';a=build(d,out,ED);self.assertEqual((a['links'],a['bytes']),(2,8192))
            raw=out.read_bytes();self.assertEqual(HEAD.unpack_from(raw),(b'BLH1',1,24,2,1,ED))
            self.assertEqual(LINK.unpack_from(raw,PAGE+DATA.size),(1,0,2,19,82,24*3600+57*60,25*3600+4*60))
            size=budget(d,True);self.assertGreater(size['possible_adjacent_pairs'],2)
            self.assertEqual((size['rail_call_rows'],size['max_calls_per_section']),(29,3))
            with ZipFile(d/'feed.zip','w') as z:
                for p in d.glob('*.txt'):z.write(p,p.name)
            self.assertEqual(build(d/'feed.zip',out,ED),a);self.assertEqual(out.read_bytes(),raw)
            # Mismatched source order aborts publication and keeps the previous edition.
            p=d/'trips.txt';p.write_text(p.read_text().replace('1_2','9999_2'))
            with self.assertRaises(ValueError):build(d,out,ED)
            self.assertEqual(out.read_bytes(),raw)
    def test_seek(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/'stop_times.txt'
            with p.open('w') as f:
                f.write('trip_id,arrival_time,departure_time,stop_id,stop_sequence,stop_headsign\n')
                for i in range(5000):
                    for j in range(2):f.write(f'{i},15:15:00,15:15:00,54,{j},"terminal, south"\n')
            self.assertEqual(count_calls(p,[(b'9',b'10',2),(b'2998',b'3000',3),(b'4999',b'4999',1)]),(12,2))
    def test_boundaries(self):
        for count in (0,1,PER,PER+1,PER*3):
            f=io.BytesIO();n,pages=write(f,((n,0,2,19,82,90000,90100) for n in range(count)),ED)
            b=f.getvalue();self.assertEqual(len(b),PAGE*(pages+1));self.assertEqual(n,count)
            for i in range(0,len(b),PAGE):self.assertEqual(crc32(b[i:i+PAGE-4]),struct.unpack_from('<I',b,i+PAGE-4)[0])
            if count:self.assertEqual(LINK.unpack_from(b,PAGE*pages+DATA.size+(count-1)%PER*LINK.size)[0],count-1)
if __name__=='__main__':unittest.main()
