# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import contextlib
import csv
from datetime import date
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools/ridebook'))
from nearby_extract import box_e5,extract
from nearby_pack import build

ED='12ab'*16
A=('47.00000','8.00000');B=('47.01000','8.02000');C=('47.02000','8.04000')
DAY='2026-12-10'
def obs(place,ts,kind='arr',day=DAY):return (*place,f'{day}T{ts}:00Z',kind)

def fixture(src):
    src.mkdir()
    def table(name,cols,records):
        with (src/(name+'.txt')).open('w',newline='') as f:
            w=csv.writer(f);w.writerow(cols.split());w.writerows(records)
    table('agency','agency_id agency_timezone',[(1,'Etc/UTC')])
    table('routes','agency_id route_id route_short_name route_type',[(1,1,'S',2),(1,2,'RE',106),(1,3,'Bus',110)])
    rows=[]
    for sid,name,lat,lon,parent in [(1,'Alp',*A,'1_station'),(2,'Alp west','47.000','7.962','1_station'),
                (3,'Birch',*B,''),(4,'Côte',*C,''),(5,'Depot','47.022','8.09',''),(6,'West','46.98','7.91',''),
                (7,'Named twice','47.01020','8.02000',''),(8,'Pass only','47.018','8.032','')]:
        rows.append((sid,name,lat,lon,0,parent))
    rows.append(('1_station','Alp',*A,1,''))
    table('stops','stop_id stop_name stop_lat stop_lon location_type parent_station',rows)
    table('calendar','service_id monday tuesday wednesday thursday friday saturday sunday start_date end_date',
           [(1,1,1,1,1,1,1,1,'20261201','20261231'),(4,1,1,1,1,1,1,1,'20420101','20421231')])
    table('calendar_dates','service_id date exception_type',[(1,'20261211',2),(3,'20261211',1)])
    trips=[];calls=[]
    def add(t,stations,cal=1,route=1,short='',block=''):
        trips.append((route,cal,t,short,block))
        for i,(sid,a,d,*flags) in enumerate(stations):
            calls.append((t,a+':00',d+':00',sid,i,'Next, stop',*(flags or (0,0))))
    add('100_0',[(1,'09:56','09:56'),(3,'10:15','10:15')],short='10',block='100')
    add('100_1',[(3,'10:18','10:18'),(8,'10:24','10:24',1,1),(4,'10:38','10:38')],route=2,short='10',block='100')
    add('102',[(2,'11:00','11:00'),(6,'11:05','11:05')],cal=3,short='village')
    add('105',[(1,'23:59','23:59'),(3,'24:17','24:18'),(4,'25:02','25:02')],short='Night')
    add('108',[(3,'10:23','10:23'),(1,'10:30','10:30')],route=3)
    add('110',[(1,'13:50','13:50'),(4,'14:00','14:00'),(1,'14:10','14:10')],short='Loop')
    for t in range(120,260):
        add(str(t),[(7 if t%2 else 3,'10:24','10:24'),(5,'10:40','10:40')],short='Same label')
    add('400',[(1,'15:40','15:40'),(3,'16:00','16:01'),(4,'16:20','16:20')],short='Through')
    add('410',[(1,'09:56','09:56'),(3,'10:15','10:15')],cal=4,short='2042')
    for t in range(1000,1550):add(str(t),[(3,'16:00','16:00'),(5,'16:12','16:12')],short='Busy')
    table('trips','route_id service_id trip_id trip_short_name block_id',trips)
    table('stop_times','trip_id arrival_time departure_time stop_id stop_sequence stop_headsign pickup_type drop_off_type',calls)

class FullLookup(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp=tempfile.TemporaryDirectory();cls.addClassCleanup(cls.temp.cleanup);cls.work=Path(cls.temp.name)
        src=cls.work/'src';fixture(src);cls.region=cls.work/'region';cls.file=cls.work/'current.rns'
        with contextlib.redirect_stdout(io.StringIO()):
            extract(src,cls.region,box_e5([7.9999,46.99,8.07,47.05]),ED)
        build(cls.region,cls.file,date(2026,12,10),date(2026,12,11))
        cls.cli=cls.work/'lookup';cls.fault=cls.work/'fault';cls.ride=cls.work/'ride'
        for name,path in [('tools/ridebook/station_lookup.cpp',cls.cli),('tests/test_station_fault.cpp',cls.fault),('tests/test_station_ride.cpp',cls.ride)]:
            subprocess.run([os.environ.get('CXX','g++'),'-O2','-std=c++17','-Wall','-Wextra','-Werror',str(ROOT/name),'-o',str(path)],check=True)
    def lookup(self,*observations,early=120,late=600,radius=200,all=False,file=None):
        args=[str(self.cli),str(file or self.file),ED,str(radius),str(early),str(late)]
        for o in observations:args.extend(o)
        if all:args.append('--all')
        return json.loads(subprocess.check_output(args))
    def test_from_ride_history(self):
        hub=self.lookup(obs(B,'10:23'))
        self.assertEqual((hub['total'],len(hub['candidates'])),(141,12));self.assertNotIn(100,[v['vehicle'] for v in hub['candidates']])
        whole=self.lookup(obs(B,'10:23'),all=True)['candidates']
        self.assertEqual(len({(v['vehicle'],v['section'],v['service_day']) for v in whole}),141)
        self.assertTrue(any(v['station']=='Named twice' for v in whole))
        history=(obs(A,'10:04'),obs(B,'10:23'));unique=self.lookup(*history)
        self.assertEqual(unique['total'],1);train=unique['candidates'][0]
        self.assertEqual((train['vehicle'],train['label'],train['delta_s'],train['next']),(100,'RE 10',480,'Côte'))
        self.assertEqual(train['next_arrival_utc'],'2026-12-10T10:38:00Z')
        self.assertEqual(self.lookup(*history),unique)
    def test_calendar_and_scope(self):
        self.assertEqual(self.lookup(obs(B,'10:23',day='2026-12-11'))['total'],0)
        night=self.lookup(obs(B,'00:19',day='2026-12-11'))['candidates'][0]
        self.assertEqual((night['label'],night['service_day'],night['delta_s']),('Night',DAY,120))
        self.assertEqual(self.lookup(obs(B,'00:17',day=DAY))['candidates'][0]['service_day'],'2026-12-09')
        self.assertEqual(self.lookup(obs(B,'10:23',day='2026-12-12'))['status'],'outside dated edition')
        self.assertEqual(self.lookup(obs(('47.00','7.9998'),'10:00'))['status'],'outside area')
        self.assertEqual(self.lookup(obs(('47.0350','8.06'),'10:23'))['status'],'no nearby rail station')
        # A near platform sees a remote sibling with the same parent, including a next call beyond the pack.
        train=self.lookup(obs(A,'11:00',day='2026-12-11'))['candidates'][0]
        self.assertEqual((train['vehicle'],train['next']),(102,'West'))
        future=self.work/'future.rns';build(self.region,future,date(2042,3,1),date(2042,3,10))
        self.assertEqual(self.lookup(obs(B,'10:15',day='2042-03-05'),file=future)['candidates'][0]['label'],'S 2042')
        quiet=self.lookup(obs(C,'10:00',day='2042-03-05'),file=future)
        self.assertEqual((quiet['status'],quiet['total']),('ok',0)) # known passenger station, empty dated timetable
    def test_loop_and_dwell(self):
        at=self.lookup(obs(A,'14:00'),early=600,late=600)
        self.assertEqual(at['total'],1);self.assertIsNone(at['candidates'][0]['occurrence']);self.assertNotIn('next',at['candidates'][0])
        train=self.lookup(obs(C,'14:00'),obs(A,'14:02'),early=600,late=600)['candidates'][0]
        self.assertEqual((train['call'],train['delta_s'],train['next']),(2,-480,None))
        # The arrival posting, call detail and next arrival use the same
        # inferred 30 s, including the boundary between two hour buckets.
        self.assertEqual(self.lookup(obs(C,'13:59'),early=0,late=0)['total'],0)
        at_c=self.lookup((*C,DAY+'T13:59:30Z','arr'),early=0,late=0)['candidates'][0]
        self.assertEqual((at_c['arrival_utc'],at_c['departure_utc']),(DAY+'T13:59:30Z',DAY+'T14:00:00Z'))
        self.assertEqual(self.lookup(obs(A,'13:50'),early=0,late=0)['candidates'][0]['next_arrival_utc'],at_c['arrival_utc'])
        self.assertEqual(self.lookup(obs(C,'14:00','dep'),early=0,late=0)['total'],1)
        # Two measured arrivals at the loop station need two distinct calls.
        self.assertEqual(self.lookup(obs(A,'14:10'),obs(A,'14:13'),early=300,late=300)['total'],0)
        self.assertEqual(self.lookup(obs(A,'13:50'),obs(A,'14:10'))['candidates'][0]['call'],2)
        self.assertEqual(self.lookup(obs(B,'10:15'),obs(B,'10:16','present'),obs(B,'10:18','dep'),early=60,late=60)['total'],1)
        for kind,residual in [('arr',60),('dep',-120),('present',0)]:
            a=self.lookup(obs(B,'10:16',kind),early=120,late=120)
            self.assertEqual(a['candidates'][0]['delta_s'],residual)
        self.assertEqual(self.lookup(obs(('47.018','8.032'),'10:24'),radius=5)['status'],'no nearby rail station')
    def test_measured_stop_log_and_tunnel_cache(self):
        subprocess.run([self.ride,self.file,ED],check=True)
    def test_capacity_and_read_faults(self):
        busy=self.lookup(obs(B,'16:00'));self.assertEqual((busy['status'],busy['total'],busy['candidates']),('search capacity reached',None,[]))
        sparse=self.lookup(obs(B,'16:00'),obs(C,'16:20'))
        self.assertEqual((sparse['total'],sparse['candidates'][0]['vehicle']),(1,400))
        subprocess.run([self.fault,self.file,ED],check=True)
if __name__=='__main__':unittest.main()
