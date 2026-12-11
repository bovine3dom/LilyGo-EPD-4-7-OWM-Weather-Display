# SPDX-License-Identifier: GPL-3.0-only
import json
from datetime import date,datetime
from pathlib import Path
import sys
import tempfile
import unittest
from zoneinfo import ZoneInfo
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools/ridebook'))
from field_alignment import RailPath
from tunnel_windows import (SURFACE,TUNNEL,UNKNOWN,combine,edge_key,exposure,intervals,
                            summary,timetable,timeline)

class TunnelWindows(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        data=ROOT/'firmware/atlas_pro'
        cls.legs=timetable(data/'travel.bin',data/'swiss.bin',date(2026,12,11),'IR26 2319',
                           ['Gotthard north','Gotthard mountain','Locarno'],0)
        cls.spans=timeline(cls.legs)

    def test_dated_mountain_train(self):
        def at(hour,minute,second):return datetime(2026,12,11,hour,minute,second,tzinfo=ZoneInfo('Europe/Zurich')).timestamp()
        for h,m,s,state in [(12,3,14,SURFACE),(12,11,30,TUNNEL),(12,15,23,SURFACE),
                            (12,17,28,SURFACE),(12,20,0,SURFACE),(12,56,0,TUNNEL),(15,0,0,'uncertain')]:
            self.assertEqual(exposure(self.spans,at(h,m,s),60),state,(h,m,s))
        self.assertEqual(exposure(self.spans,at(12,10,20),60),'uncertain') # near a lakeside portal
        rows=next(rows for a,b,rows in self.legs if (a,b)==('Göschenen','Airolo'))
        dark=[r-l for l,r,s in rows if s==TUNNEL];self.assertEqual(len(dark),1);self.assertTrue(550<dark[0]<600)
        # The surface continues through the outdoor station dwell at Flüelen.
        self.assertTrue(any(l<at(12,14,0)<at(12,29,30)<r and s==SURFACE for l,r,s in self.spans))

    def test_direction_clip_and_missing_geometry(self):
        path=RailPath('test',[(0,0,0),(50,0,50),(100,0,100),(150,0,150)])
        edges={edge_key((0,0),(50,0)):SURFACE,edge_key((50,0),(100,0)):TUNNEL}
        self.assertEqual(intervals(path,25,125,10,110,edges),[(10,35,SURFACE),(35,85,TUNNEL),(85,110,UNKNOWN)])
        self.assertEqual(intervals(path,125,25,10,110,edges),[(10,35,UNKNOWN),(35,85,TUNNEL),(85,110,SURFACE)])
        a=[(100,140,SURFACE),(140,160,TUNNEL)];b=[(100,150,SURFACE),(150,160,TUNNEL)]
        self.assertEqual(combine([a,b]),[(100,140,SURFACE),(140,150,UNKNOWN),(150,160,TUNNEL)])
        separate=timeline([('A','B',[(100,140,SURFACE)]),('C','D',[(145,155,SURFACE)])]);self.assertEqual(exposure(separate,143,0),'uncertain')

    def test_uart_chunks(self):
        with tempfile.TemporaryDirectory() as d:
            path=Path(d)/'chunks';rows=[{'time':1,'data':'old partial\r\nGN'},
                {'time':2,'data':'SS baud=9600 rail=1 bytes=75 valid=7 bad=0 rmc=2 gga=2 fix=1 used=4 view=9 q=1 age_ms=200\r\nextra\n'}]
            rows.insert(0,{'time':0,'data':'POWER boot=12345678 reset=0\n'})
            rows.extend([{'time':3,'data':'RF ms=5000 fourth=23 q=1\nRFLOG ms=4900 fourth=99 q=1\n'},
                         {'time':4,'data':'RF ms=10000 fourth=-1 q=0\nPOWER boot=deadbeef reset=0\nRF ms=10 fourth=90 q=1\n'}])
            path.write_text(''.join(json.dumps(r)+'\n' for r in rows))
            counts,rf=summary(path,[(0,10,SURFACE)],0,'12345678')
            self.assertEqual(counts,{SURFACE:{1:1}})
            self.assertEqual(rf[SURFACE],{'samples':2,'fewer_than_four':1,'median_fourth_dbhz':23})
            self.assertEqual(summary(path,[],0,'00000000'),({},{}))

if __name__=='__main__':unittest.main()
