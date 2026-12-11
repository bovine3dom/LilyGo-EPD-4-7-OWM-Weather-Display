# SPDX-License-Identifier: GPL-3.0-only
from datetime import date, datetime, time, timedelta, timezone
import csv
import io
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from zipfile import ZipFile
from zlib import crc32
from zoneinfo import ZoneInfo

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools/ridebook'))
from seasonal_card import add_lane, build, epoch_masks, rail_calendar_window, station_version
from nearby_extract import box_e5
from collections import Counter, defaultdict

CITY={'A':('44.01','8.01'),'B':('44.06','8.09'),'C':('44.09','8.12'),'Later':('44.15','8.19')}
BOX=box_e5([8.00,44.00,8.20,44.20]);HORIZON=date(2100,12,31)


def fixture(path,start='20260301',end='20271231',zone='Europe/Paris',new=False,provisional=False):
    with ZipFile(path,'w') as z:
        def table(name,cols,records):
            s=io.StringIO(newline='');w=csv.writer(s);w.writerow(cols.split());w.writerows(records);z.writestr(name+'.txt',s.getvalue())
        table('feed_info','feed_publisher_name feed_publisher_url feed_version feed_start_date feed_end_date',[('Rail','https://rail.test',start,start,end)])
        table('agency','agency_id agency_name agency_timezone',[('E','Rail',zone)])
        table('routes','route_id agency_id route_short_name route_type',[('r','E','R',2),('bus','E','Bus',3)])
        table('stops','stop_id stop_name stop_lat stop_lon location_type parent_station',
              [('a','Calanque',*CITY['A'],0,''),('b','Port',*CITY['B'],0,''),('c','Côte',*CITY['C'],0,''),
               ('v','Platform',*(CITY['Later'] if new else CITY['A']),0,'p'),('p','Moved',*(CITY['Later'] if new else CITY['A']),1,'')])
        table('calendar','service_id monday tuesday wednesday thursday friday saturday sunday start_date end_date',
              [('day',1,1,1,1,1,1,1,start,end),('mon',1,0,0,0,0,0,0,start,end)])
        ex=[('day','20261225',2)] if new else []
        for k,days in [('three',['01','08','15']),('four',['01','08','15','22']),('saturdays',['07','14','21']),('once',['29'])]:
            ex.extend((k,'202603'+d,1) for d in days)
        table('calendar_dates','service_id date exception_type',ex)
        trips=[];calls=[]
        def run(t,label,stops,cal='day',route='r',exact=True):
            trips.append((t,route,cal,label,'End',0))
            for i,(p,a,d) in enumerate(stops):calls.append((t,5+i*2,p,a,d,0,0,int(exact)))
        def std(a,b,c):return [('a',a+':00',a+':00'),('b',b+':00',b+':00'),('c',c+':00',c+':00')]
        run('ordinary','18',std('10:00','10:17','10:38'))
        run('night','Night',std('23:48','24:10','25:02'))
        run('clock','Clock',std('02:10','02:17','02:38'))
        for k in ('three','four','saturdays','once'):run(k,k,std('13:00','13:17','13:32'),k)
        run('clone1','31',std('11:00','11:20','11:40'));run('clone2','31',std('11:00','11:20','11:40'),'mon')
        run('moved','Moved',[('v','16:00:00','16:00:00'),('c','16:20:00','16:20:00')])
        run('freq','every 5 min',std('14:00','14:09','14:30'));run('approx','Estimate',std('14:00','14:09','14:30'),exact=False)
        run('nonrail','Coach',std('14:00','14:09','14:30'),route='bus')
        table('trips','trip_id route_id service_id trip_short_name trip_headsign direction_id',trips)
        table('stop_times','trip_id stop_sequence stop_id arrival_time departure_time pickup_type drop_off_type timepoint',reversed(calls))
        table('frequencies','trip_id start_time end_time headway_secs',[('freq','14:00:00','15:00:00',300)])
        if provisional:z.writestr('busone_calendar.json',json.dumps({'calendar':{'provisional':True}}))


def moment(day,h,m,zone='Europe/Paris'):
    # Python zoneinfo and the GTFS noon rule are independent of the C++ transition table.
    epoch=int(datetime.combine(day,time(12),ZoneInfo(zone)).timestamp())-43200+h*3600+m*60
    return datetime.fromtimestamp(epoch,timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')


class SeasonalCard(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp=tempfile.TemporaryDirectory();cls.addClassCleanup(cls.tmp.cleanup);cls.root=Path(cls.tmp.name)
        cls.old=cls.root/'old.zip';cls.new=cls.root/'new.zip';cls.pack=cls.root/'coast.rnc';cls.exe=cls.root/'lookup'
        fixture(cls.old);fixture(cls.new,'20261201','20261231',new=True)
        cls.report=build([cls.old,cls.new],BOX,HORIZON,cls.pack)
        subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-O2',ROOT/'tools/ridebook/station_lookup.cpp','-o',cls.exe],check=True)
    def lookup(self,*obs,early=0,late=0,path=None,report=None,allow_error=False):
        cmd=[self.exe,path or self.pack,(report or self.report)['pack']['edition'],'250',str(early),str(late)]
        for place,when,event in obs:cmd.extend([*CITY[place],when,event])
        q=subprocess.run([*cmd,'--all'],capture_output=True,text=True)
        if allow_error:return q
        self.assertEqual(q.returncode,0,q.stderr);return json.loads(q.stdout)
    def one(self,day,h,m,place='A',**kw):
        return self.lookup((place,moment(day,h,m),'arr'),**kw)
    def test_replacement_holiday_and_overnight(self):
        self.assertEqual(self.report['pack']['last'],'2026-12-31') # old edition extends a year further
        self.assertEqual(self.one(date(2026,12,25),10,0)['total'],0)
        day=date(2026,12,24);r=self.one(day,24,10,'B')['candidates'][0]
        self.assertEqual((r['basis'],r['service_day'],r['label']),('published',str(day),'Night'))
        day=date(2026,12,31);r=self.one(day,24,10,'B')['candidates'][0]
        self.assertEqual((r['basis'],r['service_day'],r['next_arrival_utc']),('published',str(day),moment(day,25,2)))
        self.assertEqual(self.one(date(2027,2,8),10,0)['total'],0) # no archived February
        self.assertEqual(self.one(date(2042,3,7),14,0)['total'],0) # incomplete times, frequencies and coach excluded
    def test_support_counts_and_simultaneous_trains(self):
        d=date(2042,3,1)
        sunday=next(d+timedelta(days=i) for i in range(7) if (d+timedelta(days=i)).weekday()==6)
        a=self.one(sunday,13,0);r=a['candidates'][0]
        self.assertEqual((a['usual_total'],a['total'],r['label'],r['runs_on'],r['weekdays'],r['reference_month']),(1,1,'four',4,5,'2026-03'))
        sat=self.one(sunday-timedelta(days=1),13,0)['candidates'][0]
        self.assertEqual((sat['label'],sat['runs_on'],sat['weekdays']),('saturdays',3,4))
        day=sunday+timedelta(days=1)
        self.assertEqual(self.one(day,11,0)['total'],2);self.assertEqual(self.one(day+timedelta(days=1),11,0)['total'],1)
        candidates=self.lookup(('A',moment(day,10,7),'dep'),('B',moment(day,10,24),'arr'),late=600)['candidates']
        self.assertEqual((len(candidates),candidates[0]['label'],candidates[0]['delta_s'],candidates[0]['next']),(1,'R 18',420,'Côte'))
    def test_clock_switch_and_2038(self):
        import calendar
        for year in (2026,2037,2042,2099):
            for m in (3,10):
                d=date(year,m,31);d-=timedelta(days=(d.weekday()+1)%7)
                for day in (d-timedelta(days=1),d,d+timedelta(days=1)):
                    r=self.one(day,2,10)['candidates'][0]
                    self.assertEqual((r['arrival_utc'],r['next_arrival_utc'],r['basis']),
                                     (moment(day,2,10),moment(day,2,17),'published' if year==2026 else 'usual'))
        self.assertEqual(self.one(date(2101,3,1),2,10)['status'],'outside dated edition')
        p=self.root/'quarter.zip';f=self.root/'quarter.rnc';fixture(p,'20260301','20260331','Asia/Kathmandu')
        meta=build([p],BOX,HORIZON,f);d=date(2042,3,7)
        r=self.lookup(('A',moment(d,2,10,'Asia/Kathmandu'),'arr'),path=f,report=meta)['candidates'][0]
        self.assertEqual(r['next_arrival_utc'],moment(d,2,17,'Asia/Kathmandu'))
    def test_integrity(self):
        pristine=self.pack.read_bytes();p=self.root/'damaged.rnc';ed=212;obs=('A',moment(date(2042,3,2),10,0),'arr')
        for offset,data in [(ed+8,b'\0\0'),(ed+124,b'\1\0'),(ed+126,struct.pack('<h',845)),(ed+76,struct.pack('<i',1)),(ed+12,b'\0')]:
            raw=bytearray(pristine);raw[offset:offset+len(data)]=data;struct.pack_into('<I',raw,4092,crc32(raw[:4092]));p.write_bytes(raw)
            self.assertNotEqual(self.lookup(obs,path=p,allow_error=True).returncode,0)
        raw=bytearray(pristine);pg=struct.unpack_from('<I',raw,104+5*12)[0];raw[pg*4096+32]^=1;p.write_bytes(raw)
        q=self.lookup(obs,path=p,allow_error=True);self.assertNotEqual(q.returncode,0)
        result=json.loads(q.stdout);self.assertIsNone(result['total']);self.assertEqual(result['candidates'],[])
    def test_mixed_timepoints(self):
        src=self.root/'mixed.zip';out=self.root/'mixed.rnc'
        with ZipFile(self.old) as original,ZipFile(src,'w') as archive:
            for name in original.namelist():
                data=original.read(name)
                if name=='stop_times.txt':
                    rs=list(csv.DictReader(io.StringIO(data.decode())))
                    for row in rs:
                        if row['trip_id']=='ordinary' and row['stop_id']=='b':row['timepoint']='0'
                    s=io.StringIO(newline='');w=csv.DictWriter(s,fieldnames=rs[0].keys());w.writeheader();w.writerows(rs);data=s.getvalue().encode()
                archive.writestr(name,data)
        rpt=build([src],BOX,HORIZON,out,mixed=True);self.assertEqual(out.read_bytes()[:4],b'RNC2')
        self.assertEqual(rpt['counts']['trips_without_exact_passenger_timepoints'],1)
        d=date(2026,3,7);obs=lambda place,h,m:self.lookup((place,moment(d,h,m),'arr'),path=out,report=rpt)
        a=obs('A',10,0)['candidates'][0]
        self.assertEqual((a['label'],a['next'],a['next_arrival_utc'],a['next_estimate_utc']),('R 18','Port',None,moment(d,10,17)))
        self.assertEqual(obs('B',10,17)['total'],0)
        self.assertEqual(obs('C',10,38)['candidates'][0]['label'],'R 18')
    def test_rail_calendar_envelope(self):
        # A mixed-mode envelope spans decades. Rail rules span one month. An explicit quiet day stays covered.
        stream=io.BytesIO()
        with ZipFile(stream,'w') as z:
            z.writestr('trips.txt','trip_id,route_id,service_id\nT,R,rail\nX,B,bus\nF,R,clock\n')
            z.writestr('frequencies.txt','trip_id\nF\n')
            z.writestr('calendar.txt','service_id,monday,tuesday,wednesday,thursday,friday,saturday,sunday,start_date,end_date\nrail,1,1,1,1,1,1,1,20261202,20261212\nbus,1,1,1,1,1,1,1,20020101,20351231\nclock,1,1,1,1,1,1,1,20020101,20351231\n')
            z.writestr('calendar_dates.txt','service_id,date,exception_type\nrail,20261201,1\nrail,20261225,2\nbus,20350101,1\n')
        with ZipFile(stream) as z:
            self.assertEqual(rail_calendar_window(z,{'R'},date(2002,1,1),date(2035,12,31)),(date(2026,12,1),date(2026,12,25)))
            self.assertEqual(rail_calendar_window(z,{'R'},date(2026,12,5),date(2026,12,10)),(date(2026,12,5),date(2026,12,10)))
            with self.assertRaises(ValueError):rail_calendar_window(z,{'missing'},date(2026,1,1),date(2027,1,1))
    def test_location_version_and_source_contract(self):
        self.assertGreater(self.report['counts']['moved_station_ids'],0)
        self.assertEqual(self.one(date(2026,12,24),16,0)['total'],0)
        self.assertEqual(self.one(date(2026,12,24),16,0,'Later')['candidates'][0]['label'],'Moved')
        bad=self.root/'provisional.zip';fixture(bad,provisional=True)
        with self.assertRaisesRegex(ValueError,'provisional'):build([bad],BOX,HORIZON,self.root/'invalid')
        f=self.report['manifest']['editions'][0]
        def other(**v):return dict(f|{'sha256':'ee'*32}|v)
        for eds in ([f,f],[f,other(publisher='https://other')],[f,other(first='2028-01-03',last='2028-05-01')]):
            with self.assertRaises(ValueError):epoch_masks(eds)
        lanes=[]
        for m in (0b0101,0b0011,0b0100):add_lane(lanes,m)
        self.assertEqual(lanes,[0b0111,0b0101])

if __name__=='__main__':unittest.main()
