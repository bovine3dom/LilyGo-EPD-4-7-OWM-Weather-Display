# SPDX-License-Identifier: GPL-3.0-only
from datetime import date
import os
from pathlib import Path
import tempfile
import unittest
from test_tunnel_windows import RailPath, TUNNEL, SURFACE, timetable, timeline
from acquisition_route import field_lines, patterns
from line_pace import ROOT, limits, pack, profile, reader, speed, unpack
from shadow_match import Clock


class LinePace(unittest.TestCase):
    def test_limit_units_and_direction(self):
        self.assertEqual(speed('125 mph'),201)
        self.assertEqual(speed('90 km/h'),90)
        for tag in ('signals','110;130','50 @ (wet)','-10','0','999',None):
            self.assertEqual(speed(tag),0)
        self.assertEqual(limits({'maxspeed':'80','maxspeed:forward':'100','maxspeed:tilting':'140'}),(100,80))

    def test_two_directions_and_stop_times(self):
        spans = [(10000,160,40),(20000,40,160)]
        for a,b in ((0,20000),(20000,0)):
            p = profile(spans,a,b,1200)
            self.assertLess(p.time(10000),400)
            self.assertEqual((p.time(a),p.time(b)),(0,1200))
            self.assertEqual((p.chain(0),p.chain(1200)),(a,b))
            self.assertEqual(p.known,1)
            for s in range(0,20001,71):
                self.assertAlmostEqual(p.chain(p.time(s)),s)
            c = Clock([(a,0,60,0),(b,1260,1320,0)],lambda x,y,dt:profile(spans,x,y,dt))
            self.assertEqual(c.times(a),(0,60))
            self.assertEqual(c.times(b),(1260,1320))
            self.assertAlmostEqual(c.chain(0,c.times(10000)[0]),10000)
            self.assertEqual(c.coverage([(0,20000,SURFACE)],0),((0,1320),))
            with self.assertRaises(ValueError):
                p.chain(1201)

    def test_missing_and_short_legs(self):
        p = profile([(99.7,0,0)],100,0,21)
        self.assertEqual((p.known,p.time(50)),(0,10.5))
        self.assertEqual(profile([(99.7,60,60)],100,0,21).time(0),21)
        self.assertLess(profile([(1000,40,40)],0,1000,15).stretch,1)
        with self.assertRaises(ValueError):
            profile([(100,30,40)],101,0,1)

    def test_book_binding(self):
        path = RailPath('leg',[(0,0,0),(50,0,50),(100,0,100)])
        rates = {((0,0),(50,0)):75,((50,0),(0,0)):85,((50,0),(100,0)):75,((100,0),(50,0)):85}
        with tempfile.TemporaryDirectory() as d:
            book = Path(d)/'travel.bin'
            book.write_bytes(b'a')
            record = pack(book,[path],rates)
            self.assertEqual(unpack(record,book,[path])['leg'],[(100,75,85)])
            with self.assertRaises(ValueError):
                unpack(record[:-1],book,[path])
            book.write_bytes(b'b')
            with self.assertRaises(ValueError):
                unpack(record,book,[path])

    @unittest.skipUnless('SPEED_FILE' in os.environ, 'set SPEED_FILE to the SPE1 field pack')
    def test_real_calls_shared_by_two_clocks(self):
        book,graph = ROOT/'travel.bin',ROOT/'swiss.bin'
        speed_at = reader(book,Path(os.environ['SPEED_FILE']))
        for number,title,a,b in (('IC21 684','Gotthard base','Bellinzona','Arth-Goldau'),
                                 ('IR26 2319','Gotthard mountain','Göschenen','Airolo')):
            def run(rate):
                return timetable(book,graph,date(2026,12,11),number,[title],0,rate)
            actual = run(speed_at)
            self.assertEqual([(x,y,t[0][0],t[-1][1]) for x,y,t in actual],
                             [(x,y,t[0][0],t[-1][1]) for x,y,t in run(None)])
            line = next(l for l in field_lines(book,graph) if l.path.title==title)
            plan = next(p for p in patterns(line,20261211,a,b,speed_at) if number in {s[0] for s in p.services})
            leg = next(t for x,y,t in actual if (x,y)==(a,b))
            dep = leg[0][0]
            m,n = max(((u-dep,v-dep) for u,v,k in leg if k==TUNNEL),key=lambda p:p[1]-p[0])
            r,s = max(plan.pairs,key=lambda p:p[1]-p[0])
            self.assertAlmostEqual(m,r,places=3)
            self.assertAlmostEqual(n,s,places=3)
            self.assertEqual(plan.state((m+n)/2,15),TUNNEL)
            self.assertIsNotNone(plan.point((m+n)/2))


if __name__ == '__main__':
    unittest.main()
